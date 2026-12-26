#include "VoiceCommands.h"
#include "GuideCues.h"
#include "Parts.h"
#include <algorithm>
#include <cctype>
#include <map>

namespace pbc
{
namespace
{
// how each part is called after "vai": article included ("vai al coro", "vai alla strofa")
struct Spoken { int part; std::vector<const char*> with; bool feminine; const char* bare; };
const std::vector<Spoken>& spokenParts()
{
    static const std::vector<Spoken> all {
        { Intro,          { "vai all'intro", "torna all'intro" },                               false, "intro" },
        { Strofa,         { "vai alla strofa", "torna alla strofa" },                           true,  "strofa" },
        { PreRitornello,  { "vai al pre coro", "vai al precoro", "torna al pre coro" },                           false, "pre coro" },
        { Ritornello,     { "vai al coro", "torna al coro", "vai al ritornello" },              false, "coro" },
        { PostChorus,     { "vai al post coro" },                                               false, "post coro" },
        { Bridge,         { "vai al bridge", "vai al ponte" },                                  false, "bridge" },
        { Instrumental,   { "vai allo strumentale" },                                           false, "strumentale" },
        { Interludio,     { "vai all'interludio" },                                             false, "interludio" },
        { Assolo,         { "vai all'assolo" },                                                 false, "assolo" },
        { Tag,            { "vai al tag" },                                                     false, "tag" },
        { Vamp,           { "vai al vamp" },                                                    false, "vamp" },
        { Refrain,        { "vai al refrain" },                                                 false, "refrain" },
        { Finale,         { "vai al finale", "vai alla fine" },                                 false, "finale" },
        { Outro,          { "vai all'outro" },                                                  false, "outro" },
    };
    return all;
}

const char* ordinal (int n, bool feminine)
{
    static const char* const m[] = { "primo", "secondo", "terzo", "quarto", "quinto" };
    static const char* const f[] = { "prima", "seconda", "terza", "quarta", "quinta" };
    return n >= 1 && n <= 5 ? (feminine ? f[n - 1] : m[n - 1]) : "";
}

std::string normalised (const std::string& text) // lower case, letters and digits, single spaces
{
    std::string out;
    for (char c : text)
    {
        const auto u = (unsigned char) c;
        if (std::isalnum (u)) out += (char) std::tolower (u);
        else if (! out.empty() && out.back() != ' ') out += ' ';
    }
    while (! out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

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
} // namespace

std::vector<VoiceCommand> voiceVocabulary (const Song& song)
{
    std::vector<VoiceCommand> out;
    std::map<int, int> highest; // part -> the highest number it has in this song
    std::map<int, bool> present;
    for (const auto& s : song.sections)
    {
        present[s.part] = true;
        highest[s.part] = std::max (highest[s.part], sectionNumber (s));
    }
    for (const auto& sp : spokenParts())
    {
        if (! present.count (sp.part)) continue;
        VoiceCommand c;
        c.part = sp.part;
        for (const auto* p : sp.with) c.phrases.push_back (p);
        out.push_back (c);
        if (highest[sp.part] > 1)
            for (int n = 1; n <= std::min (5, highest[sp.part]); ++n)
            {
                VoiceCommand one;
                one.part = sp.part;
                one.number = n;
                one.phrases.push_back (std::string (sp.feminine ? "vai alla " : "vai al ") + ordinal (n, sp.feminine) + " " + sp.bare);
                out.push_back (one);
            }
    }
    auto fixed = [&out] (VoiceCommand::Action a, std::vector<std::string> phrases)
    {
        VoiceCommand c;
        c.action = a;
        c.phrases = std::move (phrases);
        out.push_back (c);
    };
    fixed (VoiceCommand::Action::Repeat, { "ripeti la parte", "ancora una volta" });
    fixed (VoiceCommand::Action::FadeOut, { "sfuma la musica" });
    fixed (VoiceCommand::Action::FadeIn, { "torna la musica" });
    fixed (VoiceCommand::Action::Stop, { "ferma tutto" });
    fixed (VoiceCommand::Action::Play, { "fai partire" });
    fixed (VoiceCommand::Action::NextSong, { "prossima canzone" });
    return out;
}

int chooseVoiceCommand (const std::vector<double>& scores, double anything, const VoiceThresholds& t)
{
    int best = -1;
    double second = -1.0e9;
    for (int i = 0; i < (int) scores.size(); ++i)
    {
        if (best < 0 || scores[(size_t) i] > scores[(size_t) best])
        {
            if (best >= 0) second = scores[(size_t) best];
            best = i;
        }
        else
            second = std::max (second, scores[(size_t) i]);
    }
    if (best < 0 || anything - scores[(size_t) best] > t.maxBelowFree || scores[(size_t) best] - second < t.minMargin)
        return -1;
    return best;
}

int matchVoiceText (const std::vector<VoiceCommand>& vocabulary, const std::string& text)
{
    const auto said = normalised (text);
    if (said.size() < 6)
        return -1; // a single short word says too little
    int best = -1, bestDistance = 1000, second = 1000;
    for (int i = 0; i < (int) vocabulary.size(); ++i)
    {
        int d = 1000;
        for (const auto& p : vocabulary[(size_t) i].phrases)
        {
            const auto want = normalised (p);
            const int e = editDistance (said, want);
            if (e * 5 <= (int) want.size()) // one letter in five may be wrong
                d = std::min (d, e);
        }
        if (d < bestDistance) { second = bestDistance; bestDistance = d; best = i; }
        else second = std::min (second, d);
    }
    return bestDistance < 1000 && bestDistance < second ? best : -1;
}

int resolveVoiceBlock (const Song& song, const std::vector<PlayBlock>& blocks, int currentBlock, const VoiceCommand& c)
{
    if (c.action != VoiceCommand::Action::GoToPart)
        return -1;
    auto matches = [&] (int k)
    {
        const int s = blocks[(size_t) k].section;
        if (s < 0 || (size_t) s >= song.sections.size() || song.sections[(size_t) s].part != c.part) return false;
        return c.number == 0 || sectionNumber (song.sections[(size_t) s]) == c.number
            || (c.number == 1 && sectionNumber (song.sections[(size_t) s]) == 0);
    };
    const int n = (int) blocks.size();
    for (int k = currentBlock + 1; k < n; ++k)
        if (matches (k)) return k;
    for (int k = std::min (currentBlock, n - 1); k >= 0; --k)
        if (matches (k)) return k;
    return -1;
}
} // namespace pbc
