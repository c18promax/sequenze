#pragma once
#include "Song.h"
#include <string>
#include <vector>

namespace pbc
{
// A word heard on the guide track (from speech recognition), with its time in the file.
struct TimedWord
{
    std::string text;
    double start = 0.0, end = 0.0;
};

// "Chorus" -> Ritornello, "pre chorus" / "pre-ritornello" -> PreRitornello, "verse" / "strofa" -> Strofa...
// English and Italian. Returns -1 for words that are not section names ("one", "two", "build", "all in").
int partFromCue (const std::string& word, const std::string& nextWord = {});

struct CueMark
{
    int bar = 0;     // the section starts at this bar
    int part = 0;
    double time = 0.0;
};

// Each cue is spoken shortly before its section: the section starts on the first bar line after the cue.
std::vector<CueMark> cueMarksFromWords (const std::vector<TimedWord>& words, const TempoMap& tempo);

// Replaces the song's sections with the structure called by the guide (count-in / intro before the
// first cue). Returns false (song untouched) if the guide called fewer than 2 sections.
bool applyCueStructure (Song& song, const std::vector<CueMark>& marks);
} // namespace pbc
