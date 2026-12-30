#pragma once
#include <functional>
#include "TempoMap.h"
#include <cstdint>
#include <string>
#include <vector>

namespace pbc
{
struct Section
{
    std::string name;
    std::string shortName;
    uint32_t colour = 0xff808080; // ARGB
    int startBar = 0;             // 0-based
    int lengthBars = 1;
    bool loop = false;
    int part = -1;                // pbc::Part, or -1 for a custom name
    int id = 0;                   // stable within the song (arrangements refer to it); 0 = not assigned yet
    uint32_t loopMask = 0;        // which loop lanes play in this section (bit i = lane i)

    int appClick = -1;            // multitracks with a click: 1 = here the app's click plays instead, 0 = never, -1 = by part

    int endBar() const { return startBar + lengthBars; }
};

struct Track
{
    std::string name;
    std::string file;
    bool active = true;
    bool stereo = true;
    int outputPair = 0; // 0 = outputs 1-2, 1 = outputs 3-4, ...
    int monoOutput = -1; // >= 0: summed to mono on this single output (0 = out 1), so the desk can pan it
    float gainDb = 0.0f;
    float pan = 0.0f; // -1 .. +1
    bool muted = false; // the mixer's M, kept with the song like the levels
    int role = 0;     // pbc::TrackRole (guessed from the name at import, editable)
    float measuredLufs = -100.0f;    // filled by the import analysis (click / guide only)
    float measuredTruePeak = -100.0f;
};

// The same song recorded (or rendered) in another key. files[i] replaces tracks[i].file;
// an empty entry keeps the original file (click, guide, drums are never transposed).
struct KeyVersion
{
    std::string key;
    int semitones = 0;
    bool generated = false;          // rendered by the app (lives in the deletable cache)
    std::string cacheFolder;
    std::vector<std::string> files;
};

// A loop (shaker, tambourine, percussion...) played in time with the song in the sections that enable it.
struct LoopLane
{
    std::string name;
    std::string file;
    float gainDb = 0.0f;
    int monoOutput = -1;   // >= 0: summed to mono on this output
    int outputPair = 0;
    bool muted = false;
    double sourceBpm = 0.0; // 0 = guessed from the length (or from "120bpm" in the name)
};
static constexpr int maxLoopLanes = 16;

// The order the blocks are played in (non-destructive): section ids, repeats allowed.
struct Arrangement
{
    std::string name;
    std::vector<int> blocks;
};

struct PadSlot
{
    std::string key; // e.g. "D"
    std::string file;
    float gainDb = 0.0f;
};

// A song never modifies audio files: sections are regions expressed in bars.
class Song
{
public:
    std::string title;
    std::string key;            // of the original multitrack
    std::string artist, album;
    std::string cover;          // name of the picture in the library ("" = none)
    TempoMap tempo;
    std::vector<Track> tracks;  // empty tracks => "empty song" (click + pad only)
    std::vector<PadSlot> pads;
    std::vector<Section> sections;
    std::string ltcStart;       // timecode of its first sample, "HH:MM:SS:FF" (the library gives one to every song)
    std::vector<KeyVersion> versions;
    int activeVersion = -1;     // -1 = original files
    double lengthSeconds = 0.0; // longest stem
    double playingSeconds() const; // how long it lasts as it is played: the blocks of the arrangement, or the whole file
    bool analysed = false;      // grid / structure analysis already ran (it never runs twice by itself)
    bool meterChosen = false;         // time signature given at import: the analysis keeps it
    double chartBpm = 0.0;            // BPM given at import (0 = none): says what a click stands for
    bool userEditedStructure = false; // the analysis never overwrites the user's own structure
    std::vector<Arrangement> arrangements;
    int activeArrangement = -1;  // -1 = "Originale": every section in file order
    int nextSectionId = 1;
    std::vector<LoopLane> loopLanes;
    bool generatedGuide = false; // spoken cues from the user's guide kit (default for empty songs)
    // the app's own strips, per song (a multitrack keeps its own levels)
    float clickGainDb = 0.0f, guideGainDb = 0.0f, padGainDb = -3.0f;
    int clickOn = -1;            // -1: default (on for empty songs, off for multitracks with their own click)
    bool guideMuted = false, padMuted = false;
    // the app's click: on by default in empty songs, and in multitracks with a Click track (it then plays only
    // where that track has no click: see ClickMask); multitracks without a Click track: opt in from the mixer
    bool clickEnabledByDefault() const { return clickOn >= 0 ? clickOn == 1 : (isEmpty() || hasClickTrack()); }
    bool hasClickTrack() const
    {
        for (const auto& t : tracks)
            if (t.role == 1 && t.active) // TrackRole::Click
                return true;
        return false;
    }
    bool originalGuideInArrangements = true; // multitracks: the song's own guide also in arrangements (the generated one only if chosen)
    // pad by key (from the pad folder): 0 = the default sound, -1 = no pad, n = sound n
    int padSound = 0;
    std::string padFile;         // a file chosen by hand for this song (wins over the folder)
    std::string padKey;          // the key picked on the pad keys ("" = the song's key)
    float padCutoffHz = 20000.0f; // low-pass on the pad (20000 = open)

    // ---- arrangement ----
    bool manualOutputs = false;  // outputs chosen by hand in the mixer: spreadOutputs() leaves them alone
    // One mono output for each track of a card with `outputs` outputs. Click and guide keep theirs for
    // themselves; more tracks than outputs: the music shares. Two outputs only: everything in stereo on 1-2.
    void spreadOutputs (int outputs);
    void ensureSectionIds();     // gives an id to new sections (and to duplicated ones)
    void syncArrangements();     // after structure edits: drops blocks whose section no longer exists
    int sectionIndexById (int id) const;
    // Section indexes in playing order (the active arrangement, or all sections).
    std::vector<int> playOrder() const;
    // Creates an arrangement as a copy of the current play order and makes it active. Returns its index.
    int newArrangementFromCurrent (const std::string& name);
    // Edits on the active arrangement (on "Originale" a copy is made first, called "Arrangiamento N").
    Arrangement& editableArrangement();

    // Keeps the sections covering the audio after the grid moved: first section from the first
    // (partial) bar of the file, last one to its end.
    void fitSectionsToAudio();
    // The bar the audio starts in. A few hundredths of a second before bar 1 are not a bar of their own.
    int firstAudioBar() const;
    // Songs saved with an empty "bar 0" made out of those few hundredths: it goes away. True if something changed.
    bool dropEmptyFirstBar();
    void removeLoopLane (int lane); // and its column in every section

    const std::string& fileForTrack (size_t trackIndex) const;
    std::string currentKey() const;

    bool isEmpty() const { return tracks.empty(); }
    // Every audio file path the song uses (tracks, recorded key versions, loops, pad), so missing ones can be
    // found again: fix gets each path and returns the new one, or "" to keep it. Returns how many changed.
    int relinkFiles (const std::function<std::string (const std::string&)>& fix);
    // Bar 1 at this point of the audio (like "Set 1.1.1 here"): the parts stay on the same audio
    // (moved by whole bars), and whatever is left before bar 1 is removed.
    void setBarOneAt (double seconds);
    // Removes the parts before bar 1 (a part across it is cut at bar 1). Returns how many changed.
    int removeBeforeBarOne();
    int totalBars() const;
    int sectionIndexAtBar (int bar) const; // -1 if none

    // Structure editing (all in bars). They return false if the request is invalid.
    bool splitSectionAtBar (int bar, const std::string& newName = {});
    // Removes a section: its bars go to the previous one (to the next one if it is the first).
    bool removeSection (int index);
    // Empty songs: the parts sit one after the other, so these keep them back to back
    // (the parts that follow move). A removed part also leaves every arrangement.
    bool deleteSectionRipple (int index);
    bool setSectionLength (int index, int bars);
    // The grid read at double (or half) the real tempo, e.g. a click playing eighths: the parts stay
    // where they are in the audio. Halving picks the bar phase that puts most parts on a downbeat.
    void halveTempo();
    // takes a track out of the song (and of its key versions); the file on disk is not touched
    bool removeTrack (int index);
    // a track to another place in the list (and in its key versions); `to` is its final index
    bool moveTrack (int from, int to);
    void doubleTempo();
    // A different time signature (4/4, 3/4, 6/8, 2/4...): the tempo and the parts stay where they are
    // in the audio; bar 1 moves to the beat that puts most parts on a downbeat.
    void setMeter (int numerator, int denominator, bool slow = false);
    // A new grid: the parts stay where they are in the audio, on the nearest new bar line.
    void regrid (const TempoMap& now);
    bool mergeWithNext (int index);
    bool moveBoundary (int index, int newBar); // boundary between index and index + 1
    bool renameSection (int index, const std::string& name, const std::string& shortName);

    int64_t sectionStartSample (int index, double sampleRate) const; // -1 if invalid
    int sectionIndexAtSample (int64_t sample, double sampleRate) const;
};
// Tempo of a loop file: from "120bpm" in its name, else the whole number of bars closest to the song's tempo.
double guessLoopBpm (double seconds, double songBpm, const std::string& name, double beatsPerBar, int& bars);
} // namespace pbc
