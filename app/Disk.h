#pragma once
#include "ResamplingSource.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// Everything the app reads from the disk goes through here. It is written for the worst case: many tracks on an
// old external disk, where moving the head costs more than reading. So: big pieces instead of many small ones,
// one place that decides who reads next, the background work out of the way of what is playing, and the songs of
// the setlist copied to this computer beforehand.
namespace disk
{
// ---------------------------------------------------------------------------------------------
// A small file kept in memory for as long as someone reads it, shared by all of them. For MP3: the decoder walks
// through all of it anyway (macOS twice, only to know how long it is), and after that the disk is left alone.
// Null: too big, or enough is kept already.
// ---------------------------------------------------------------------------------------------
struct WholeFile
{
    static std::shared_ptr<const WholeFile> get (const juce::File&, bool onlyIfThere = false); // any thread
    ~WholeFile() { kept -= size; }
    juce::HeapBlock<char> data;
    juce::int64 size = 0;
    static std::atomic<juce::int64> kept; // bytes, all together
};

// ---------------------------------------------------------------------------------------------
// A file read in pieces of `window` bytes, whatever the size the decoder asks for
// ---------------------------------------------------------------------------------------------
class BulkInput : public juce::InputStream
{
public:
    BulkInput (const juce::File& f, int windowBytes);
    bool ok() const { return in.openedOk(); }
    void setWindow (int bytes) { window = juce::jmax (4096, bytes); }
    void forget();                         // gives the memory of the window back
    void keep (std::shared_ptr<const WholeFile> w) { if (w != nullptr && w->size == length) { whole = std::move (w); forget(); } }
    juce::int64 getTotalLength() override { return length; }
    juce::int64 getPosition() override { return pos; }
    bool setPosition (juce::int64 p) override { pos = juce::jlimit ((juce::int64) 0, length, p); return true; }
    bool isExhausted() override { return pos >= length; }
    int read (void* dest, int bytes) override;
    static std::atomic<juce::int64> total;  // bytes asked to the disks since the start, and in how many pieces
    static std::atomic<int> pieces;

private:
    juce::FileInputStream in;
    juce::int64 length = 0, pos = 0, start = 0; // start: where in the file the window begins
    int window, have = 0;
    juce::HeapBlock<char> data;
    int room = 0;
    std::shared_ptr<const WholeFile> whole; // then the disk is not needed
};

// A reader for the file (its copy on this computer, if there is one). Null if it cannot be read. Any thread.
std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& original, int windowBytes = 1 << 20, BulkInput** input = nullptr);

// An open file, shared by everything that plays it (both banks of a track, both engines in a transition).
struct AudioFile
{
    static std::shared_ptr<AudioFile> open (const juce::File& original); // null if it cannot be read
    juce::File original, source;
    std::unique_ptr<juce::AudioFormatReader> reader;
    BulkInput* input = nullptr;            // owned by the reader
    bool compressed = false;               // small on the disk: a window of it lasts for many seconds
    bool slowSeek = false;
    std::atomic<bool> seekReady { false }; // JUCE's MP3 reader walks through the file at the first long jump
    int channels = 2;
    juce::int64 stamp = 0, size = 0;
    std::mutex lock;                       // one reader thread at a time
};

// ---------------------------------------------------------------------------------------------
// One track as the engine plays it: a ring of samples at the card's rate, filled by the reader threads
// ---------------------------------------------------------------------------------------------
class DiskStream
{
public:
    DiskStream (std::shared_ptr<AudioFile> file, int channels); // no file: silence
    ~DiskStream();

    enum Use { parked, resting, idle, wanted, sounding }; // parked: no memory; resting: keeps what it has, reads nothing
    void prepare (double deviceRate, double secondsAhead);
    void seek (juce::int64 sample);
    void setUse (Use u);                                  // any thread
    Use use() const { return (Use) wantedUse.load(); }
    bool ready (int samples) const;                       // these samples from the current position are here
    juce::int64 position() const { return next.load(); }

    // audio thread: the next n samples (silence where they are missing), then moves on
    void read (juce::AudioBuffer<float>& dest, int n);
    static std::atomic<int> missed;                       // blocks of a playing track that were not there in time

private:
    friend class Readers;
    double buffered() const;                              // seconds from the current position
    bool hungry() const;                                  // has something to read
    void fill();                                          // reader thread
    void quiet();                                         // waits until the audio thread is out of the ring

    std::shared_ptr<AudioFile> file;
    const int channels;
    std::unique_ptr<ResamplingSource> source;
    double rate = 48000.0, ahead = 8.0;
    juce::int64 length = 0;

    std::atomic<juce::int64> next { 0 }, from { 0 }, to { 0 }; // [from, to) is in the ring
    std::atomic<float*> ring { nullptr };
    std::atomic<int> inside { 0 };
    std::atomic<int> wantedUse { parked };
    juce::int64 origin = 0;                               // the sample at index 0 (changes only while nobody reads)
    int capacity = 0;
    juce::HeapBlock<float> memory;
    bool busy = false;                                    // under the readers' lock
};

// The end of a song's streams: closing them may have to wait for the piece being read, so nobody waits here.
void letGo (std::shared_ptr<void> streams);

// Background work (waves, loudness, copies...) calls this between one piece and the next: it returns when what is
// playing has enough ahead of it, or when `stop` says so.
void giveWay (const std::function<bool()>& stop);

// ---------------------------------------------------------------------------------------------
// Copies on this computer of files that live on another disk
// ---------------------------------------------------------------------------------------------
bool isExternal (const juce::File&);                      // another disk than the one of the app

class Copies
{
public:
    static Copies& get();
    ~Copies();
    void open (const juce::File& folder);                 // where they are; reads the list

    juce::File readable (const juce::File& original);     // the copy if it is there and still the same, else the original
    bool available (const juce::File& original);          // there, or copied (asks the disk only if it is not copied)
    bool identity (const juce::File& original, juce::int64& size, juce::int64& stamp); // also with the disk unplugged

    void want (const std::vector<juce::File>& originals); // the songs to keep here, most important first
    void setHeld (bool h) { held = h; }                   // while something plays: nothing is copied
    void clear();
    struct State { int files = 0, done = 0; juce::int64 bytes = 0; bool full = false; };
    State state();
    juce::int64 maxBytes = 12LL << 30, keepFree = 10LL << 30;

    // one file, exactly the same samples: WAV / AIFF become FLAC (half the size), the others are copied as they are
    static bool copyFile (const juce::File& original, const juce::File& folder, const juce::String& name, juce::File& made, const std::function<bool()>& stop);

private:
    struct Entry { juce::int64 size = 0, stamp = 0, bytes = 0, used = 0; juce::String name; };
    void run();
    void save();
    bool makeRoom (juce::int64 bytes);

    std::mutex lock;
    std::condition_variable wake;
    juce::File folder;
    std::map<juce::String, Entry> entries;                // by the original's path
    std::vector<juce::File> wanted;
    std::atomic<bool> held { false }, quit { false }, full { false }, changed { false };
    std::thread worker;
};
} // namespace disk
