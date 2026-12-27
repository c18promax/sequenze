#include "Parts.h"
#include <string>

namespace pbc
{
namespace
{
const PartInfo parts[] = {
    { "Count-in",     "CI", 0xff7f8c8d },
    { "Intro",        "I",  0xff3aa6a0 },
    { "Strofa",       "S",  0xff6a5acd },
    { "Pre-coro",     "PC", 0xff5b9bd5 },
    { "Coro",         "C",  0xffd98c3f },
    { "Bridge",       "B",  0xffc2547a },
    { "Interludio",   "IL", 0xff8bb04a },
    { "Assolo",       "A",  0xff9b7fd1 },
    { "Finale",       "F",  0xff8d6e63 },
    { "Tag",          "T",  0xffd4a72c },
    { "Vamp",         "VP", 0xff4a9e78 },
    { "Post-coro",    "PoC", 0xffc98a52 },
    { "Strumentale",  "ST", 0xff6fa35a },
    { "Breakdown",    "BD", 0xff5f7d8c },
    { "Turnaround",   "TA", 0xff7aa37d },
    { "Outro",        "O",  0xff9e7461 },
    { "Refrain",      "R",  0xffe0a050 },
    { "A cappella",   "AC", 0xffb0b8c4 },
    { "Rap",          "RP", 0xffb05f9e },
    { "Esortazione",  "ES", 0xffd17a5e },
};
constexpr int numParts = static_cast<int> (sizeof (parts) / sizeof (parts[0]));
} // namespace

int partTypeCount() { return numParts; }

const PartInfo& partInfo (int partType)
{
    if (partType < 0) partType = 0;
    if (partType >= numParts) partType = numParts - 1;
    return parts[partType];
}

void renumberParts (Song& song)
{
    int total[numParts] = {};
    int seen[numParts] = {};

    for (const auto& s : song.sections)
        if (s.part >= 0 && s.part < numParts)
            ++total[s.part];

    for (auto& s : song.sections)
    {
        if (s.part < 0 || s.part >= numParts)
            continue;

        const auto& info = parts[s.part];
        const int occurrence = ++seen[s.part];
        if (total[s.part] > 1)
        {
            s.name = std::string (info.name) + " " + std::to_string (occurrence);
            s.shortName = std::string (info.shortName) + std::to_string (occurrence);
        }
        else
        {
            s.name = info.name;
            s.shortName = info.shortName;
        }
    }
}

bool setSectionPart (Song& song, int sectionIndex, int partType)
{
    if (sectionIndex < 0 || static_cast<size_t> (sectionIndex) >= song.sections.size()
        || partType < 0 || partType >= numParts)
        return false;

    auto& s = song.sections[static_cast<size_t> (sectionIndex)];
    s.part = partType;
    s.colour = parts[partType].colour;
    renumberParts (song);
    return true;
}

int guessedPartForIndex (int sectionIndex, int totalSections)
{
    if (sectionIndex <= 0) return Intro;
    if (totalSections >= 3 && sectionIndex == totalSections - 1) return Finale;

    static const int cycle[6] = { Strofa, Ritornello, Strofa, Ritornello, Bridge, Ritornello };
    return cycle[(sectionIndex - 1) % 6];
}
bool usesAppClick (const Section& s) { return s.appClick >= 0 ? s.appClick == 1 : (s.part == Finale || s.part == Outro); }
} // namespace pbc
