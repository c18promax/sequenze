#include "GuideCues.h"
#include "Cues.h"
#include "Parts.h"
#include <cctype>
#include <cmath>

namespace pbc
{
namespace
{
std::vector<std::string> words (const std::string& name)
{
    std::string base = name;
    const auto dot = base.find_last_of ('.');
    if (dot != std::string::npos && base.size() - dot <= 5) base = base.substr (0, dot);
    std::vector<std::string> out;
    std::string cur;
    auto flush = [&] { if (! cur.empty()) out.push_back (cur); cur.clear(); };
    for (char c : base)
    {
        const auto u = (unsigned char) c;
        if (std::isdigit (u))
        {
            if (! cur.empty() && ! std::isdigit ((unsigned char) cur.back())) flush();
            cur += c;
        }
        else if (std::isalpha (u) || c == '-')
        {
            if (! cur.empty() && std::isdigit ((unsigned char) cur.back())) flush();
            cur += (char) std::tolower (u);
        }
        else
            flush();
    }
    flush();
    return out;
}

// digits -> number; a date or a serial number in a file name is not a part number (and must not overflow)
int smallNumber (const std::string& digits)
{
    return digits.empty() || digits.size() > 4 ? 0 : std::stoi (digits);
}

int countWord (const std::string& w)
{
    static const char* en[] = { "one", "two", "three", "four", "five", "six", "seven", "eight" };
    // (single digits "1".."8" are handled below)
    static const char* it[] = { "uno", "due", "tre", "quattro", "cinque", "sei", "sette", "otto" };
    for (int i = 0; i < 8; ++i)
        if (w == en[i] || w == it[i]) return i + 1;
    if (w.size() == 1 && w[0] >= '1' && w[0] <= '8') return w[0] - '0';
    return 0;
}
} // namespace

CueFileInfo parseCueFileName (const std::string& fileName)
{
    CueFileInfo info;
    const auto w = words (fileName);
    for (size_t i = 0; i < w.size(); ++i)
    {
        const int p = partFromCue (w[i], i + 1 < w.size() ? w[i + 1] : std::string());
        if (p >= 0 && info.part < 0)
        {
            info.part = p;
            if ((p == PreRitornello || p == PostChorus) && i + 1 < w.size() && partFromCue (w[i + 1]) == Ritornello) ++i; // "pre chorus"
            continue;
        }
        if (w[i] == "count" || w[i] == "countin" || w[i] == "conteggio") { info.part = info.part < 0 ? -2 : info.part; continue; }
        if (std::isdigit ((unsigned char) w[i][0]) && info.part >= 0 && info.number == 0)
            info.number = smallNumber (w[i]);
        else if (info.part < 0 && info.count == 0)
            info.count = countWord (w[i]);
    }
    if (info.part == -2) info.part = -1;
    if (info.part >= 0) info.count = 0;
    return info;
}

int findCue (const std::vector<CueFileInfo>& kit, int part, int number)
{
    int generic = -1, any = -1;
    for (size_t i = 0; i < kit.size(); ++i)
    {
        if (kit[i].part != part) continue;
        if (number > 0 && kit[i].number == number) return (int) i;
        if (kit[i].number == 0 && generic < 0) generic = (int) i;
        if (any < 0) any = (int) i;
    }
    return generic >= 0 ? generic : (number == 0 ? any : generic);
}

int findCount (const std::vector<CueFileInfo>& kit, int count)
{
    for (size_t i = 0; i < kit.size(); ++i)
        if (kit[i].part < 0 && kit[i].count == count) return (int) i;
    return -1;
}

int sectionNumber (const Section& s)
{
    const auto& n = s.name;
    size_t i = n.size();
    while (i > 0 && std::isdigit ((unsigned char) n[i - 1])) --i;
    return smallNumber (n.substr (i));
}

std::vector<GuideEvent> guideEventsForBlock (const Song& song, const std::vector<PlayBlock>& blocks, int k, int next,
                                             const std::vector<CueFileInfo>& kit, double sr)
{
    std::vector<GuideEvent> ev;
    if (k < 0 || k >= (int) blocks.size() || kit.empty())
        return ev;
    const auto& sec = song.sections[(size_t) blocks[(size_t) k].section];
    const int lastBar = sec.endBar() - 1;

    if (sec.part == CountIn)
    {
        const int beats = std::max (1, song.tempo.timeSignature().numerator);
        for (int b = 0; b < beats; ++b)
        {
            const int cue = findCount (kit, b + 1);
            if (cue >= 0)
                ev.push_back ({ song.tempo.barToSample (lastBar + (double) b / beats, sr), cue });
        }
        return ev;
    }

    if (next >= 0 && next < (int) blocks.size())
    {
        const auto& to = song.sections[(size_t) blocks[(size_t) next].section];
        if (to.part >= 0 && to.part != CountIn)
        {
            const int cue = findCue (kit, to.part, sectionNumber (to));
            if (cue >= 0)
                ev.push_back ({ song.tempo.barToSample (lastBar, sr), cue });
        }
    }
    return ev;
}
} // namespace pbc
