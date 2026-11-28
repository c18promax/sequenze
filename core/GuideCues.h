#pragma once
#include "Jump.h"
#include "Song.h"
#include <string>
#include <vector>

namespace pbc
{
// A spoken-cue file of the user's guide kit, recognised from its name:
//   "Intro.wav", "Verse.wav", "Strofa 2.wav", "Coro.mp3", "Pre-chorus.wav", "Bridge.wav", "Tag.wav"
//   "1.wav" ... "8.wav" (or "one", "uno"...) for the count-in.
struct CueFileInfo
{
    int part = -1;    // pbc::Part
    int number = 0;   // "Strofa 2" -> 2 (0 = any)
    int count = 0;    // 1..8 for count words
    bool valid() const { return part >= 0 || count > 0; }
};
CueFileInfo parseCueFileName (const std::string& fileName);

// Index of the best cue for a part ("Strofa 2" first, then a plain "Strofa"), -1 if none.
int findCue (const std::vector<CueFileInfo>& kit, int part, int number);
int findCount (const std::vector<CueFileInfo>& kit, int count);
int sectionNumber (const Section& s); // trailing number of its name, 0 if none

struct GuideEvent
{
    int64_t sample = 0; // file samples
    int cue = -1;       // index in the kit
};

// The generated guide while block `k` plays: the announcement of what follows (`next`, -1 = end)
// on the first beat of the block's last bar; in a count-in block the count on every beat of its last bar.
std::vector<GuideEvent> guideEventsForBlock (const Song& song, const std::vector<PlayBlock>& blocks, int k, int next,
                                             const std::vector<CueFileInfo>& kit, double sampleRate);
} // namespace pbc
