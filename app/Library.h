#pragma once
#include "Song.h"
#include <juce_core/juce_core.h>
#include <functional>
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

// What happens when a song of a setlist ends (as in Playback)
enum class TransitionMode
{
    CueNext = 0, // stops; the next song is loaded, ready to start
    Stay,        // stops and stays on this song
    AutoLink,    // the next song starts on the sample this one ends
    Overlap,     // the next song starts with the last part of this one, which plays to its end
    Crossfade    // the next song starts with the last part of this one, which fades out over 4 bars
};
const char* transitionName (TransitionMode m);

struct Transition
{
    TransitionMode mode = TransitionMode::CueNext;
    bool continuePad = true; // the pad goes on into the next song (off: it fades when the song ends)
};

struct Setlist
{
    juce::String id;
    juce::String name;
    juce::StringArray songIds;
    std::map<juce::String, juce::String> keys; // the key each song is played in here (pbc::keyCode)
    juce::String keyOf (const juce::String& songId) const { const auto it = keys.find (songId); return it != keys.end() ? it->second : juce::String(); }
    std::map<juce::String, Transition> transitions; // after the song with that id (only non-default ones are saved)
    Transition transitionAfter (const juce::String& songId) const
    {
        const auto it = transitions.find (songId);
        return it != transitions.end() ? it->second : Transition();
    }
};

class Library
{
public:
    explicit Library (juce::File rootFolder = defaultFolder());
    static juce::File defaultFolder();
   #if PBC_FREE_PITCH
    static bool copyFrom (const juce::File& from, const juce::File& to);
   #endif
    static juce::File appDataFolder();   // guide kit, speech model, transposed versions

    void loadAll();

    // ---- songs ----
    const std::vector<LibrarySong>& songs() const { return songList; }
    LibrarySong* findSong (const juce::String& id);
    juce::String addSong (const pbc::Song& song);          // returns the new id (and saves)
    bool updateSong (const juce::String& id, const pbc::Song& song); // saves only if something changed
    // the timecode a song starts from: one for each, it stays with the song wherever it is in a setlist
    const LibrarySong* songWithLtcStart (const std::string& start, const juce::String& except) const;
    std::string freeLtcStart (const juce::String& id) const;
    void removeSong (const juce::String& id);             // also removes it from every setlist

    // ---- setlists ----
    std::vector<Setlist>& setlists() { return setlistList; }
    Setlist* findSetlist (const juce::String& id);
    juce::String addSetlist (const juce::String& name);
    void saveSetlist (const Setlist& s);
    void removeSetlist (const juce::String& id);
    // The key of a song in one setlist. The other setlists that have it keep the one they were showing.
    void setKeyIn (const juce::String& setlistId, const juce::String& songId, const juce::String& code);
    void keepKeys (const juce::String& songId); // writes down the key in use wherever none is written
    // `gone` becomes `now` in every setlist: newCode turns its key into the one of the new song
    void replaceSong (const juce::String& gone, const juce::String& now, const std::function<juce::String (const juce::String&)>& newCode);
    juce::File backUp (const juce::String& songId) const; // a copy of its file in "Unite"

    // ---- app settings (free-form JSON object) ----
    juce::var loadSettings() const;
    void saveSettings (const juce::var& settings) const;

    // ---- JSON ----
    static juce::var songToVar (const pbc::Song& song);
    static pbc::Song songFromVar (const juce::var& v);
    static juce::String songToJson (const pbc::Song& song);

    std::function<void (const juce::String& id)> onSongSaved; // something of a song has just changed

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
