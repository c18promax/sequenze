#pragma once
#include "Song.h"
#include <string>
#include <vector>

namespace pbc
{
// "Chorus" -> Ritornello, "pre chorus" / "pre-ritornello" -> PreRitornello, "verse" / "strofa" -> Strofa...
// English and Italian. Returns -1 for words that are not section names ("one", "two", "build", "all in").
int partFromCue (const std::string& word, const std::string& nextWord = {});

struct CueMark
{
    int bar = 0;     // the section starts at this bar
    int part = 0;    // -1: something was called here, but the name was not understood
    double time = 0.0;
};

// A stretch of speech in the guide track, found by its level: exact times, whatever the recognition says.
struct SpokenPhrase
{
    double start = 0.0, end = 0.0;
    double lastWord = 0.0; // where its last word (or number) starts
};
std::vector<SpokenPhrase> findPhrases (const float* mono, int64_t numSamples, double sampleRate);

// The part a phrase calls, from its text: "Chorus, two, three, four" -> Ritornello. counts: how many numbers it says.
int partFromPhrase (const std::string& text, int& counts);

// Each cue is spoken shortly before its section: the section starts on the first bar line after the cue.
// texts[i] is what was understood of phrases[i]. A phrase with no part name makes
// a part only if it counts into it ("... two, three, four"): it is there, its name is left to the user (part -1).
std::vector<CueMark> cueMarksFromPhrases (const std::vector<SpokenPhrase>& phrases, const std::vector<std::string>& texts, const TempoMap& tempo);

// Replaces the song's sections with the structure called by the guide (count-in / intro before the
// first cue). Returns false (song untouched) if the guide called fewer than 2 sections.
bool applyCueStructure (Song& song, const std::vector<CueMark>& marks);
} // namespace pbc
