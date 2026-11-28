#pragma once
#include "Song.h"
#include <juce_core/juce_core.h>
#include <map>
#include <vector>

// The song library and the setlists, saved as small JSON files (the audio is never copied: the songs
// point to the multitrack files where they are).
//
//   <Documents>/Sequenze/Canzoni/<id>.json
//   <Documents>/Sequenze/Scalette/<id>.json
//   <Documents>/Sequenze/impostazioni.json
// (folders of the old name "PlaybackCustom" are renamed the first time)
struct LibrarySong
{
    juce::String id;
    pbc::Song song;
};

struct Setlist
{
    juce::String id;
    juce::String name;
    juce::StringArray songIds;
};

class Library
{
public:
    explicit Library (juce::File rootFolder = defaultFolder());
    static juce::File defaultFolder();
    static juce::File appDataFolder();   // guide kit, speech model, transposed versions

    void loadAll();

    // ---- songs ----
    const std::vector<LibrarySong>& songs() const { return songList; }
    LibrarySong* findSong (const juce::String& id);
    juce::String addSong (const pbc::Song& song);          // returns the new id (and saves)
    bool updateSong (const juce::String& id, const pbc::Song& song); // saves only if something changed
    void removeSong (const juce::String& id);             // also removes it from every setlist

    // ---- setlists ----
    std::vector<Setlist>& setlists() { return setlistList; }
    Setlist* findSetlist (const juce::String& id);
    juce::String addSetlist (const juce::String& name);
    void saveSetlist (const Setlist& s);
    void removeSetlist (const juce::String& id);

    // ---- app settings (free-form JSON object) ----
    juce::var loadSettings() const;
    void saveSettings (const juce::var& settings) const;

    // ---- JSON ----
    static juce::var songToVar (const pbc::Song& song);
    static pbc::Song songFromVar (const juce::var& v);
    static juce::String songToJson (const pbc::Song& song);

    juce::File rootFolder() const { return root; }

private:
    juce::File songFile (const juce::String& id) const { return root.getChildFile ("Canzoni").getChildFile (id + ".json"); }
    juce::File setlistFile (const juce::String& id) const { return root.getChildFile ("Scalette").getChildFile (id + ".json"); }
    static juce::String newId();
    static bool writeAtomically (const juce::File& f, const juce::String& text);

    juce::File root;
    std::vector<LibrarySong> songList;
    std::vector<Setlist> setlistList;
    std::map<juce::String, juce::String> savedJson; // last JSON written for each song id
};
