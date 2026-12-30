#pragma once
#include "Library.h"
#include "Tags.h"
#include "Ui.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <optional>

// Author, album and cover of a song, and the ".sequenza" file that carries the work done on it.
namespace songinfo
{
// ---- covers: small JPEGs in <Documents>/Sequenze/Copertine; the song keeps the file's name ----
juce::File coversFolder (const Library&);
std::string saveCover (const Library&, const juce::Image&);           // "" if it cannot
juce::Image cover (const Library&, const std::string& name);          // from a cache; null if there is none

// ---- what the files say: ID3 tags of the first track that has some, or a picture in the folder ----
struct Found { juce::String artist, album, bpm, key; juce::Image cover; };
Found lookInFiles (const juce::Array<juce::File>& files);

// ---- "<Title>.sequenza", next to the multitrack: grid, parts, arrangements, levels, author, cover.
//      The tracks are named relative to its folder, so the folder can go to another computer ----
constexpr const char* extension = "sequenza";
juce::File folderOf (const pbc::Song&);                               // where its tracks are; File() if there is none
juce::String toSidecar (const Library&, const pbc::Song&, const juce::File& folder, juce::int64 stamp);
juce::String toSidecar (const juce::File& covers, const pbc::Song&, const juce::File& folder, juce::int64 stamp);
juce::int64 stampOf (const juce::File& sidecar);                      // 0: not one of ours
std::optional<pbc::Song> fromSidecar (const Library&, const juce::File& sidecar); // the cover is put in the library
// The sidecar in the files' folder that is about exactly these tracks (File() if none)
juce::File sidecarFor (const juce::Array<juce::File>& files);

// Writes the sidecars, a little after the last change. Never over somebody else's work: a file that was
// changed elsewhere meanwhile is kept as "<Title> (precedente).sequenza".
class Writer
{
public:
    explicit Writer (Library& l) : library (l) {}
   #if PBC_FREE_PITCH
    inline static bool writes = false; // the files beside the tracks belong to Sequenze: read, never written
   #else
    inline static bool writes = true;
   #endif
    void load();                                                      // which file belongs to which song
    void changed (const juce::String& songId);
    void adopt (const juce::String& songId, const juce::File& sidecar); // the song was opened from this file
    void removed (const juce::String& songId);
    void tick();                                                      // when nothing plays: one file at a time
    void flush();
    bool write (const juce::String& songId);
    juce::File fileFor (const juce::String& songId) const;

private:
    struct Link { juce::String path; juce::int64 stamp = 0; };
    // Everything the writing needs, so that it can happen away from the window: the disk may be asleep
    struct Job { juce::String id; pbc::Song song; juce::File folder, covers; juce::String base; std::vector<juce::String> taken; Link old; };
    bool prepare (const juce::String& id, Job&);
    static bool perform (const Job&, Link& made);
    void finish();                                                    // takes the results of the background
    void saveLinks() const;
    std::mutex resultLock;
    std::vector<std::pair<juce::String, Link>> results;
    std::atomic<bool> working { false };
    Library& library;
    std::map<juce::String, Link> links;
    std::map<juce::String, juce::uint32> waiting;                     // song -> when it changed
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withThreadName ("Sequenze sidecars").withNumberOfThreads (1) }; // last: goes first
};

// The square with the cover: click or drop a picture; right click takes it away
class CoverWell : public juce::Component, public juce::FileDragAndDropTarget
{
public:
    CoverWell() { setSize (300, 76); }
    void set (juce::Image i) { image = std::move (i); repaint(); }
    const juce::Image& get() const { return image; }
    std::function<void()> onChange;

    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray& f) override { return f.size() == 1 && juce::File (f[0]).hasFileExtension ("jpg;jpeg;png;gif"); }
    void filesDropped (const juce::StringArray& f, int, int) override { over = false; take (juce::File (f[0])); }
    void fileDragEnter (const juce::StringArray&, int, int) override { over = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { over = false; repaint(); }

private:
    void take (const juce::File&);
    juce::Image image;
    bool over = false;
    std::unique_ptr<juce::FileChooser> chooser;
};
} // namespace songinfo
