#pragma once
#include "Song.h"
#include <cstdint>

namespace pbc
{
// Musical parts a section can be. Section::part holds one of these (or -1 for a custom name).
enum Part : int
{
    // (new parts are appended at the end so saved songs keep their meaning)
    CountIn = 0, Intro, Strofa, PreRitornello, Ritornello, Bridge, Interludio, Assolo, Finale, Tag, Vamp,
    PostChorus, Instrumental, Breakdown, Turnaround, Outro, Refrain, Acapella, Rap, Exhortation
};

struct PartInfo
{
    const char* name;
    const char* shortName;
    uint32_t colour; // ARGB
};

int partTypeCount();
const PartInfo& partInfo (int partType);

// Gives the section its part (name, short name, colour) and renumbers repeated parts:
// "Strofa 1", "Strofa 2", but a part used only once stays plain ("Intro").
bool setSectionPart (Song& song, int sectionIndex, int partType);
void renumberParts (Song& song);

// First guess for a new, unanalysed song: Intro, then Strofa / Ritornello / Bridge..., Finale last.
// The real structure is up to the user (or to the import assistant, later).
int guessedPartForIndex (int sectionIndex, int totalSections);
} // namespace pbc
