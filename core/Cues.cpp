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
    if (w == "acapella" || w == "acappella" || w == "accapella" || w == "accappella" || w == "a-cappella" || w == "a-capella" || (w == "a" && (next == "cappella" || next == "capella")))
        return Acapella;
    if (w == "rap") return Rap;
    if (w == "exhortation" || w == "exhort" || w == "esortazione") return Exhortation;
    return -1;
}

std::vector<SpokenPhrase> findPhrases (const float* x, int64_t n, double sr)
{
    // level every 10 ms
    const auto hop = (int64_t) std::max (1.0, sr * 0.01);
    std::vector<float> level;
    for (int64_t i = 0; i + hop <= n; i += hop)
    {
        double sum = 0.0;
        for (int64_t k = i; k < i + hop; ++k) sum += (double) x[k] * x[k];
        level.push_back ((float) std::sqrt (sum / (double) hop));
    }
    if (level.empty()) return {};

    // speech: from 26 dB under the voice (the loudest moments, not one single peak), and never the noise floor
    auto sorted = level;
    std::sort (sorted.begin(), sorted.end());
    const float voice = sorted[sorted.size() - 1 - std::min (sorted.size() - 1, std::max<size_t> (10, sorted.size() / 200))];
    if (voice < 1.0e-4f) return {};
    const float noise = sorted[sorted.size() / 2];
    const float on = std::max (voice * 0.05f, std::min (noise * 4.0f, voice * 0.3f));

    // words: runs above the threshold (shorter than 40 ms: a click), a short breath inside a word is still the word
    struct Run { size_t a, b; };
    std::vector<Run> words;
    for (size_t i = 0; i < level.size(); ++i)
    {
        if (level[i] < on) continue;
        if (! words.empty() && i - words.back().b <= 8) words.back().b = i + 1;
        else words.push_back ({ i, i + 1 });
    }
    words.erase (std::remove_if (words.begin(), words.end(), [] (const Run& r) { return r.b - r.a < 4; }), words.end());

    std::vector<SpokenPhrase> out;
    const double step = (double) hop / sr;
    for (const auto& w : words)
    {
        const double a = (double) w.a * step, b = (double) w.b * step;
        if (! out.empty() && a - out.back().end < 0.55 && b - out.back().start < 8.0)
        {
            out.back().end = b;
            if (b - a > 0.08) out.back().lastWord = a;
        }
        else
            out.push_back ({ a, b, a });
    }
    return out;
}

namespace
{
std::vector<std::string> splitWords (const std::string& text)
{
    std::vector<std::string> w;
    std::string cur;
    for (char c : text + " ")
    {
        const auto u = (unsigned char) c;
        if (std::isalnum (u) || u >= 0x80 || (c == '-' && ! cur.empty())) cur += c;
        else if (! cur.empty()) { w.push_back (cur); cur.clear(); }
    }
    return w;
}

// The numbers in a word: "two" -> "2", "2-3-4" and "234" -> "234", "" if it is something else
std::string numbersIn (const std::string& raw)
{
    std::string digits;
    bool other = false;
    for (char c : raw)
    {
        if (std::isdigit ((unsigned char) c)) digits += c;
        else other = other || c != '-';
    }
    if (! digits.empty()) return other ? std::string() : digits;
    const auto w = clean (raw);
    static const char* const names[2][8] = { { "one", "two", "three", "four", "five", "six", "seven", "eight" },
                                             { "uno", "due", "tre", "quattro", "cinque", "sei", "sette", "otto" } };
    for (const auto& language : names)
        for (int n = 0; n < 8; ++n)
            if (w == language[n]) return std::to_string (n + 1);
    return {};
}
} // namespace

namespace
{
int editDistance (const std::string& a, const std::string& b)
{
    std::vector<int> row (b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = (int) j;
    for (size_t i = 1; i <= a.size(); ++i)
    {
        int diagonal = row[0];
        row[0] = (int) i;
        for (size_t j = 1; j <= b.size(); ++j)
        {
            const int up = row[j];
            row[j] = std::min ({ up + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1) });
            diagonal = up;
        }
    }
    return row[b.size()];
}

// The Italian names come out of the recognition a little bent ("Stova", "Pre-corro"): only long names,
// and only when nothing was understood exactly
int partAlmost (const std::string& raw)
{
    auto w = clean (raw);
    w.erase (std::remove (w.begin(), w.end(), '-'), w.end());
    int best = -1, bestDistance = 100;
    for (const char* name : { "strofa", "precoro", "ritornello", "strumentale", "interludio", "assolo", "esortazione" })
    {
        const std::string n (name);
        const int d = editDistance (w, n);
        if (d < bestDistance && w.size() >= 5 && d * 3 <= (int) n.size()) { bestDistance = d; best = partFromCue (n); }
    }
    return best;
}
} // namespace

int partFromPhrase (const std::string& text, int& counts)
{
    const auto w = splitWords (text);
    counts = 0;
    int part = -1;
    char last = 0;
    for (size_t i = 0; i < w.size(); ++i)
    {
        for (char n : numbersIn (w[i]))
        {
            if (n == last + 1 || last == 0) ++counts; // one after the other: "two, two, two" is not a count
            last = n;
        }
        const int p = partFromCue (w[i], i + 1 < w.size() ? w[i + 1] : std::string());
        if (p >= 0 && part < 0) part = p; // the first name said: "pre chorus" is not a chorus
    }
    for (size_t i = 0; i < w.size() && part < 0; ++i) part = partAlmost (w[i]);
    return part;
}

std::vector<CueMark> cueMarksFromPhrases (const std::vector<SpokenPhrase>& phrases, const std::vector<std::string>& texts, const TempoMap& tempo)
{
    std::vector<CueMark> marks;
    const double tolerance = 0.25 / tempo.beatsPerBar(); // a cue just before the bar line belongs to that bar
    for (size_t i = 0; i < phrases.size() && i < texts.size(); ++i)
    {
        int counts = 0;
        const int part = partFromPhrase (texts[i], counts);
        if (part < 0 && counts < 2) // not a part ("build", "all in")
            continue;
        // the part starts on the first bar line after the cue; counted in, after the last number
        const double from = counts >= 2 ? phrases[i].lastWord : phrases[i].start;
        const int bar = (int) std::floor (tempo.secondsToBar (from) + tolerance) + 1;

        if (part < 0 && (marks.empty() || (marks.size() == 1 && marks[0].time < 0.0)))
        {
            // the count-in: what it counts into is the intro, unless a name says otherwise
            if (counts >= 3) marks.assign (1, { bar, Intro, -1.0 });
            continue;
        }
        if (marks.size() == 1 && marks[0].time < 0.0)
        {
            if (bar <= marks[0].bar + 1) marks.clear();
            else marks[0].time = 0.0;
        }

        if (! marks.empty())
        {
            auto& prev = marks.back();
            if (bar <= prev.bar) { if (part >= 0) prev.part = part; continue; } // corrected / repeated cue
            if (part < 0 && bar - prev.bar <= 1) continue;                      // "Chorus" and then its count, one bar later
            if (part >= 0 && part == prev.part && bar - prev.bar <= 1) { prev.bar = bar; continue; } // called early, then counted in
        }
        marks.push_back ({ bar, part, phrases[i].start });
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
    int unnamed = 0;
    for (size_t i = 0; i < song.sections.size(); ++i)
        if (! setSectionPart (song, (int) i, song.sections[i].part)) // called, but not understood: a name to choose
        {
            song.sections[i].name = "Parte " + std::to_string (++unnamed);
            song.sections[i].shortName = "?" + std::to_string (unnamed);
        }
    song.syncArrangements(); // new structure: old arrangements lose their blocks
    return true;
}
} // namespace pbc
