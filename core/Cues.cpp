#include "Cues.h"
#include "Parts.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace pbc
{
namespace
{
std::string clean (const std::string& w)
{
    std::string out;
    for (char c : w)
    {
        const auto u = (unsigned char) c;
        if (std::isalpha (u)) out += (char) std::tolower (u);
        else if (c == '-' && ! out.empty()) out += '-';
    }
    while (! out.empty() && out.back() == '-') out.pop_back();
    return out;
}
} // namespace

int partFromCue (const std::string& raw, const std::string& nextRaw)
{
    const auto w = clean (raw), next = clean (nextRaw);
    if (w.empty()) return -1;

    const bool nextIsChorus = next.rfind ("chor", 0) == 0 || next.rfind ("rit", 0) == 0 || next == "coro";
    if (w == "pre-chorus" || w == "prechorus" || w == "pre-ritornello" || w == "preritornello" || w == "pre-coro" || w == "precoro")
        return PreRitornello;
    if (w == "pre" && (nextIsChorus || next.empty()))
        return PreRitornello;
    if (w == "post-chorus" || w == "postchorus" || (w == "post" && (nextIsChorus || next.empty())))
        return PostChorus;
    if (w == "intro") return Intro;
    if (w == "verse" || w == "verses" || w == "strofa" || w == "strofe" || w == "verso") return Strofa;
    if (w == "chorus" || w == "choruses" || w == "ritornello" || w == "rit" || w == "coro") return Ritornello;
    if (w == "refrain") return Refrain;
    if (w == "bridge" || w == "ponte" || w == "special") return Bridge;
    if (w == "interlude" || w == "interludio") return Interludio;
    if (w == "instrumental" || w == "strumentale") return Instrumental;
    if (w == "breakdown") return Breakdown;
    if (w == "turnaround" || w == "turn") return Turnaround;
    if (w == "solo" || w == "assolo") return Assolo;
    if (w == "ending" || w == "end" || w == "finale" || w == "fine") return Finale;
    if (w == "outro") return Outro;
    if (w == "tag") return Tag;
    if (w == "vamp") return Vamp;
    if (w == "acapella" || w == "acappella" || w == "a-cappella" || w == "a-capella" || (w == "a" && (next == "cappella" || next == "capella")))
        return Acapella;
    if (w == "rap") return Rap;
    if (w == "exhortation" || w == "exhort" || w == "esortazione") return Exhortation;
    return -1;
}

std::vector<CueMark> cueMarksFromWords (const std::vector<TimedWord>& words, const TempoMap& tempo)
{
    std::vector<CueMark> marks;
    for (size_t i = 0; i < words.size(); ++i)
    {
        const int part = partFromCue (words[i].text, i + 1 < words.size() ? words[i + 1].text : std::string());
        if (part < 0)
            continue;
        // "chorus" right after "pre" was already taken as the pre-chorus
        if (part == Ritornello && i > 0 && words[i].start - words[i - 1].end < 0.6)
        {
            const int prev = partFromCue (words[i - 1].text, words[i].text);
            if (prev == PreRitornello || prev == PostChorus)
                continue;
        }

        const double beatsPerBar = tempo.beatsPerBar();
        const double startBar = tempo.secondsToBar (words[i].start) + 0.25 / beatsPerBar; // a quarter-beat of tolerance
        const int bar = (int) std::floor (startBar) + 1;

        if (! marks.empty())
        {
            auto& prev = marks.back();
            if (bar == prev.bar) { prev.part = part; continue; }                 // corrected / repeated cue
            if (part == prev.part && bar - prev.bar <= 2) continue;             // "chorus... chorus"
        }
        marks.push_back ({ bar, part, words[i].start });
    }
    return marks;
}

bool applyCueStructure (Song& song, const std::vector<CueMark>& marks)
{
    if (marks.size() < 2)
        return false;

    const int first = (int) std::floor (song.tempo.secondsToBar (0.0) + 1e-6);
    const int last = song.lengthSeconds > 0.0 ? (int) std::ceil (song.tempo.secondsToBar (song.lengthSeconds) - 1e-6)
                                              : marks.back().bar + 8;
    std::vector<Section> secs;
    auto add = [&] (int start, int end, int part)
    {
        if (end <= start) return;
        Section s;
        s.startBar = start;
        s.lengthBars = end - start;
        s.part = part;
        secs.push_back (s);
    };

    if (marks.front().bar > first)
        add (first, marks.front().bar, marks.front().part == Intro ? (int) CountIn : (int) Intro);
    for (size_t i = 0; i < marks.size(); ++i)
    {
        const int end = i + 1 < marks.size() ? marks[i + 1].bar : std::max (last, marks[i].bar + 1);
        add (std::max (first, marks[i].bar), end, marks[i].part);
    }
    if (secs.size() < 2)
        return false;

    song.sections = secs;
    for (size_t i = 0; i < song.sections.size(); ++i)
        setSectionPart (song, (int) i, song.sections[i].part);
    song.syncArrangements(); // new structure: old arrangements lose their blocks
    return true;
}
} // namespace pbc
