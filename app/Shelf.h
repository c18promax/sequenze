#pragma once
#include "Cloud.h"
#include "Song.h"
#include <functional>
#include <map>
#include <mutex>

// The songs in the personal space: "<Title>/01 Click.ogg ... brano.sequenza" and "~scalette/<Name>.json".
// One thing at a time, on its own thread; the window only looks at the state.
class Shelf : private juce::Thread
{
public:
    struct Entry { juce::String title; juce::int64 bytes = 0; std::vector<cloud::Item> items; };
    struct State
    {
        std::vector<Entry> songs, setlists;
        juce::int64 used = 0, room = 0;
        bool known = false;           // it answered at least once
        juce::String doing, error;    // what it is at; what went wrong last
        float progress = 0.0f;
        int waiting = 0;
    };
    Shelf (juce::String keyId, juce::String key, double gigabytes, juce::File covers, juce::File local);
    ~Shelf() override;

    State state() const;
    void look();                                                           // reads the list again
    void send (const pbc::Song&);                                          // in place of the one with this title
    void sendSetlist (const juce::String& name, const juce::String& json);
    void fetch (const juce::String& title);                                // then onSong
    void fetchSetlist (const juce::String& name);                          // its songs that are missing here, then onSetlist
    void remove (const juce::String& title, bool setlist);
    void cancel();                                                         // everything
    bool here (const juce::String& title) const { return fileOf (title).existsAsFile(); }
    juce::File fileOf (const juce::String& title) const { return local.getChildFile (title).getChildFile (songFile); }
    static juce::String nameFor (const pbc::Song&);
    static bool toOgg (const juce::File& in, const juce::File& out, const std::function<bool (float)>& progress);

    // message thread
    std::function<void (juce::File sidecar)> onSong;
    std::function<void (juce::String name, juce::var)> onSetlist;
    std::function<void (bool)> onAccess;                                   // the key is good, or was taken away

    static constexpr const char* songFile = "brano.sequenza";
    static constexpr const char* listFolder = "~scalette/";

private:
    struct Job { juce::String what; std::function<cloud::Space::Result()> work; };
    void add (Job);
    void run() override;
    cloud::Space::Result readAll();
    cloud::Space::Result get (const juce::String& title);
    cloud::Space::Result put (pbc::Song, const juce::String& title);
    bool go (float p);                                                     // progress; false: stop
    std::optional<Entry> entry (const juce::String& title) const;
    template <typename F> void tell (F&& f);

    cloud::Space space;
    juce::File covers, local;
    mutable std::mutex lock;
    State now;
    std::vector<Job> jobs;
    std::atomic<bool> stop { false };
    std::shared_ptr<int> alive = std::make_shared<int> (0);
};
