#include <cctype>
#include <cstdlib>
#include "Song.h"
#include "Parts.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
int Song::totalBars() const
{
    return sections.empty() ? 0 : sections.back().endBar();
}

int Song::sectionIndexAtBar (int bar) const
{
    for (size_t i = 0; i < sections.size(); ++i)
        if (bar >= sections[i].startBar && bar < sections[i].endBar())
            return static_cast<int> (i);
    return -1;
}

bool Song::splitSectionAtBar (int bar, const std::string& newName)
{
    const int i = sectionIndexAtBar (bar);
    if (i < 0 || bar <= sections[static_cast<size_t> (i)].startBar)
        return false;

    Section second = sections[static_cast<size_t> (i)];
    second.startBar = bar;
    second.lengthBars = sections[static_cast<size_t> (i)].endBar() - bar;
    if (! newName.empty())
    {
        second.name = newName;
        second.shortName = newName.substr (0, 2);
        second.part = -1;
    }
    else if (second.part < 0)
    {
        second.name += " 2";
        second.shortName += "2";
    }
    second.loop = false;

    ensureSectionIds();
    const int firstId = sections[static_cast<size_t> (i)].id;
    second.id = nextSectionId++;
    sections[static_cast<size_t> (i)].lengthBars = bar - sections[static_cast<size_t> (i)].startBar;
    sections.insert (sections.begin() + i + 1, second);

    // in every arrangement the block that was split becomes its two halves, in order
    for (auto& a : arrangements)
    {
        std::vector<int> b;
        for (int id : a.blocks)
        {
            b.push_back (id);
            if (id == firstId) b.push_back (second.id);
        }
        a.blocks = b;
    }
    renumberParts (*this);
    return true;
}

void Song::ensureSectionIds()
{
    for (const auto& s : sections)
        nextSectionId = std::max (nextSectionId, s.id + 1);
    std::vector<int> seen;
    for (auto& s : sections)
    {
        if (s.id <= 0 || std::find (seen.begin(), seen.end(), s.id) != seen.end())
            s.id = nextSectionId++;
        seen.push_back (s.id);
    }
}

int Song::sectionIndexById (int id) const
{
    for (size_t i = 0; i < sections.size(); ++i)
        if (sections[i].id == id) return (int) i;
    return -1;
}

void Song::syncArrangements()
{
    ensureSectionIds();
    for (auto& a : arrangements)
    {
        std::vector<int> b;
        for (int id : a.blocks)
            if (sectionIndexById (id) >= 0)
                b.push_back (id);
        a.blocks = b;
    }
    if (activeArrangement >= (int) arrangements.size())
        activeArrangement = -1;
}

double Song::playingSeconds() const
{
    if (activeArrangement < 0 || (size_t) activeArrangement >= arrangements.size()) return lengthSeconds;
    double sum = 0.0;
    for (int i : playOrder())
        sum += tempo.barToSeconds (sections[(size_t) i].endBar()) - tempo.barToSeconds (sections[(size_t) i].startBar);
    return sum;
}

std::vector<int> Song::playOrder() const
{
    std::vector<int> order;
    if (activeArrangement >= 0 && (size_t) activeArrangement < arrangements.size())
    {
        for (int id : arrangements[(size_t) activeArrangement].blocks)
        {
            const int i = sectionIndexById (id);
            if (i >= 0) order.push_back (i);
        }
        return order;
    }
    for (size_t i = 0; i < sections.size(); ++i)
        order.push_back ((int) i);
    return order;
}

int Song::newArrangementFromCurrent (const std::string& name)
{
    ensureSectionIds();
    Arrangement a;
    a.name = name;
    for (int i : playOrder())
        a.blocks.push_back (sections[(size_t) i].id);
    arrangements.push_back (a);
    activeArrangement = (int) arrangements.size() - 1;
    return activeArrangement;
}

Arrangement& Song::editableArrangement()
{
    if (activeArrangement < 0 || (size_t) activeArrangement >= arrangements.size())
        newArrangementFromCurrent ("Arrangiamento " + std::to_string (arrangements.size() + 1));
    return arrangements[(size_t) activeArrangement];
}

bool Song::mergeWithNext (int index)
{
    if (index < 0 || static_cast<size_t> (index) + 1 >= sections.size())
        return false;

    ensureSectionIds();
    auto& a = sections[static_cast<size_t> (index)];
    const auto& b = sections[static_cast<size_t> (index) + 1];
    const int aId = a.id, bId = b.id;
    a.lengthBars = b.endBar() - a.startBar;
    sections.erase (sections.begin() + index + 1);

    // "A B" becomes "A" (now longer); a B played on its own is gone with it
    for (auto& arr : arrangements)
    {
        std::vector<int> out;
        for (size_t k = 0; k < arr.blocks.size(); ++k)
        {
            if (arr.blocks[k] == bId)
                continue;
            out.push_back (arr.blocks[k]);
            if (arr.blocks[k] == aId && k + 1 < arr.blocks.size() && arr.blocks[k + 1] == bId)
                ++k;
        }
        arr.blocks = out;
    }
    renumberParts (*this);
    syncArrangements();
    return true;
}

bool Song::removeSection (int index)
{
    if (index < 0 || (size_t) index >= sections.size() || sections.size() < 2)
        return false;
    if (index > 0)
    {
        ensureSectionIds();
        const int goneId = sections[(size_t) index].id;
        for (auto& a : arrangements) // played on its own, the removed block just disappears
            a.blocks.erase (std::remove (a.blocks.begin(), a.blocks.end(), goneId), a.blocks.end());
        return mergeWithNext (index - 1);
    }

    ensureSectionIds();
    const int firstId = sections[0].id;
    auto& next = sections[1];
    next.lengthBars = next.endBar() - sections[0].startBar;
    next.startBar = sections[0].startBar;
    sections.erase (sections.begin());
    for (auto& a : arrangements) // the removed block disappears from the arrangements
        a.blocks.erase (std::remove (a.blocks.begin(), a.blocks.end(), firstId), a.blocks.end());
    renumberParts (*this);
    syncArrangements();
    return true;
}

bool Song::deleteSectionRipple (int index)
{
    if (index < 0 || (size_t) index >= sections.size() || sections.size() < 2)
        return false;
    ensureSectionIds();
    const auto gone = sections[(size_t) index];
    const bool shift = gone.part != CountIn; // removing the count-in leaves bar 1 where it is
    sections.erase (sections.begin() + index);
    if (shift)
        for (size_t j = (size_t) index; j < sections.size(); ++j)
            sections[j].startBar -= gone.lengthBars;
    for (auto& a : arrangements)
        a.blocks.erase (std::remove (a.blocks.begin(), a.blocks.end(), gone.id), a.blocks.end());
    renumberParts (*this);
    syncArrangements();
    return true;
}

bool Song::setSectionLength (int index, int bars)
{
    if (index < 0 || (size_t) index >= sections.size() || bars < 1 || bars > 512)
        return false;
    const int delta = bars - sections[(size_t) index].lengthBars;
    if (delta == 0)
        return false;
    sections[(size_t) index].lengthBars = bars;
    for (size_t j = (size_t) index + 1; j < sections.size(); ++j)
        sections[j].startBar += delta;
    return true;
}

bool Song::removeTrack (int index)
{
    if (index < 0 || (size_t) index >= tracks.size())
        return false;
    tracks.erase (tracks.begin() + index);
    for (auto& v : versions)
        if ((size_t) index < v.files.size() && v.files.size() == tracks.size() + 1)
            v.files.erase (v.files.begin() + index);
    return true;
}

bool Song::moveTrack (int from, int to)
{
    const int n = (int) tracks.size();
    if (from < 0 || from >= n || to < 0 || to >= n || from == to)
        return false;
    auto move = [from, to] (auto& v)
    {
        auto item = v[(size_t) from];
        v.erase (v.begin() + from);
        v.insert (v.begin() + to, item);
    };
    move (tracks);
    for (auto& v : versions)
        if ((int) v.files.size() == n)
            move (v.files);
    return true;
}

void Song::halveTempo()
{
    const double oldBar = tempo.barToSeconds (1.0) - tempo.barToSeconds (0.0);
    // which old bars become downbeats: the parity most part boundaries are on
    int odd = 0, even = 0;
    for (const auto& s : sections)
        ((s.startBar % 2 + 2) % 2 == 1 ? odd : even)++;
    const int phase = odd > even ? 1 : 0;
    auto newBar = [phase] (int b) { const int d = b - phase; return d >= 0 ? (d + 1) / 2 : -((-d) / 2); }; // half bars round up

    const double first = tempo.firstBarSeconds() + phase * oldBar; // new bar 0 = old bar `phase`

    std::vector<std::pair<double, double>> changes;
    for (const auto& c : tempo.tempoChanges())
        changes.push_back ({ (c.beat - phase * tempo.beatsPerBar()) / 2.0, c.bpm / 2.0 });
    tempo.clearTempoChanges();
    tempo.setInitialBpm (tempo.initialBpm() / 2.0);
    tempo.setFirstBarSeconds (first);
    for (auto [beat, bpm] : changes)
        if (beat > 0.0) tempo.addTempoChange (beat, bpm);

    for (auto& s : sections)
    {
        const int a = newBar (s.startBar), b = newBar (s.endBar());
        s.startBar = a;
        s.lengthBars = std::max (1, b - a);
    }
}

void Song::doubleTempo()
{
    std::vector<std::pair<double, double>> changes;
    for (const auto& c : tempo.tempoChanges())
        changes.push_back ({ c.beat * 2.0, c.bpm * 2.0 });
    tempo.clearTempoChanges();
    tempo.setInitialBpm (tempo.initialBpm() * 2.0);
    for (auto [beat, bpm] : changes)
        tempo.addTempoChange (beat, bpm);
    for (auto& s : sections)
    {
        s.startBar *= 2;
        s.lengthBars *= 2;
    }
}

void Song::spreadOutputs (int outputs)
{
    if (manualOutputs) return;
    int alone = 0;
    for (const auto& t : tracks)
        if (t.active && (t.role == 1 || t.role == 2)) ++alone; // click, guide
    const bool room = outputs > 2 && outputs > alone;
    int next = 0, shared = 0;
    for (auto& t : tracks)
    {
        if (! t.active) continue;
        t.outputPair = 0;
        t.monoOutput = -1;
        if (room && (t.role == 1 || t.role == 2)) t.monoOutput = next++;
    }
    for (auto& t : tracks)
        if (t.active && room && t.monoOutput < 0)
            t.monoOutput = alone + shared++ % (outputs - alone);
}

void Song::regrid (const TempoMap& now)
{
    std::vector<int> a, b;
    for (const auto& s : sections)
    {
        a.push_back ((int) std::lround (now.secondsToBar (tempo.barToSeconds (s.startBar))));
        b.push_back ((int) std::lround (now.secondsToBar (tempo.barToSeconds (s.endBar()))));
    }
    tempo = now;
    int free = sections.empty() ? 0 : a[0];
    for (size_t i = 0; i < sections.size(); ++i) // in order, never overlapping, a bar at least
    {
        sections[i].startBar = std::max (free, a[i]);
        sections[i].lengthBars = std::max (1, b[i] - sections[i].startBar);
        free = sections[i].endBar();
    }
}

void Song::setMeter (int numerator, int denominator, bool slow)
{
    const TimeSignature now { numerator, denominator, slow };
    if (numerator < 1 || denominator < 1)
        return;
    if (now.compound() || tempo.timeSignature().compound())
    {
        // to or from 6/8 the old bar lines mean nothing: bar 1 stays where it was put
        TempoMap t = tempo;
        t.setTimeSignature (now);
        regrid (t);
        return;
    }
    const double oldBpb = tempo.beatsPerBar();
    const double newBpb = numerator * 4.0 / denominator;
    if (numerator < 1 || denominator < 1 || (std::abs (oldBpb - newBpb) < 1e-9 && tempo.timeSignature().denominator == denominator))
        return;

    // part boundaries in quarter beats from the current bar 0
    std::vector<std::pair<double, double>> parts;
    for (const auto& s : sections)
        parts.push_back ({ s.startBar * oldBpb, s.endBar() * oldBpb });

    // where the new bar 1 goes: the whole beat that puts most part starts on a downbeat
    int bestPhase = 0, bestHits = -1;
    for (int p = 0; p < (int) std::ceil (newBpb - 1e-9); ++p)
    {
        int hits = 0;
        for (auto [a, b] : parts)
        {
            const double r = std::fmod (a - p, newBpb);
            if (std::abs (r) < 1e-6 || std::abs (std::abs (r) - newBpb) < 1e-6) ++hits;
        }
        if (hits > bestHits) { bestHits = hits; bestPhase = p; }
    }
    const double phase = bestPhase;
    const double first = tempo.beatToSeconds (phase);

    std::vector<std::pair<double, double>> changes;
    for (const auto& c : tempo.tempoChanges())
        changes.push_back ({ c.beat - phase, c.bpm });
    tempo.clearTempoChanges();
    tempo.setTimeSignature ({ numerator, denominator });
    tempo.setFirstBarSeconds (first);
    for (auto [beat, bpm] : changes)
        if (beat > 0.0) tempo.addTempoChange (beat, bpm);

    auto newBar = [&] (double beat) { return (int) std::ceil ((beat - phase) / newBpb - 1e-6); }; // part of a bar: the next one
    for (size_t i = 0; i < sections.size(); ++i)
    {
        const int a = newBar (parts[i].first), b = newBar (parts[i].second);
        sections[i].startBar = a;
        sections[i].lengthBars = std::max (1, b - a);
    }
}

bool Song::moveBoundary (int index, int newBar)
{
    if (index < 0 || static_cast<size_t> (index) + 1 >= sections.size())
        return false;

    auto& a = sections[static_cast<size_t> (index)];
    auto& b = sections[static_cast<size_t> (index) + 1];
    if (newBar <= a.startBar || newBar >= b.endBar())
        return false;

    const int end = b.endBar();
    a.lengthBars = newBar - a.startBar;
    b.startBar = newBar;
    b.lengthBars = end - newBar;
    return true;
}

bool Song::renameSection (int index, const std::string& name, const std::string& shortName)
{
    if (index < 0 || static_cast<size_t> (index) >= sections.size())
        return false;
    sections[static_cast<size_t> (index)].name = name;
    sections[static_cast<size_t> (index)].shortName = shortName;
    return true;
}

int64_t Song::sectionStartSample (int index, double sampleRate) const
{
    if (index < 0 || static_cast<size_t> (index) >= sections.size())
        return -1;
    return tempo.barToSample (sections[static_cast<size_t> (index)].startBar, sampleRate);
}

int Song::sectionIndexAtSample (int64_t sample, double sampleRate) const
{
    const double bar = tempo.secondsToBar (static_cast<double> (sample) / sampleRate);
    return sectionIndexAtBar (static_cast<int> (std::floor (bar + 1e-9)));
}
const std::string& Song::fileForTrack (size_t trackIndex) const
{
    if (activeVersion >= 0 && (size_t) activeVersion < versions.size())
    {
        const auto& v = versions[(size_t) activeVersion];
        if (trackIndex < v.files.size() && ! v.files[trackIndex].empty())
            return v.files[trackIndex];
    }
    return tracks[trackIndex].file;
}

std::string Song::currentKey() const
{
    if (activeVersion >= 0 && (size_t) activeVersion < versions.size())
        return versions[(size_t) activeVersion].key;
    return key;
}
int Song::firstAudioBar() const
{
    const double head = tempo.firstBarSeconds();
    if (head > 0.0 && head < 0.1) return 0;
    return (int) std::floor (tempo.secondsToBar (0.0) + 1e-6);
}

bool Song::dropEmptyFirstBar()
{
    const double head = tempo.firstBarSeconds();
    if (isEmpty() || sections.empty() || head < 0.0 || head >= 0.1 || sections.front().startBar >= 0)
        return false;
    while (sections.size() > 1 && sections.front().endBar() <= 0)
        sections.erase (sections.begin());
    if (auto& s = sections.front(); s.startBar < 0)
    {
        const int end = std::max (1, s.endBar());
        s.startBar = 0;
        s.lengthBars = end;
    }
    syncArrangements();
    return true;
}

void Song::fitSectionsToAudio()
{
    if (sections.empty() || lengthSeconds <= 0.0)
        return;
    const int first = firstAudioBar();
    const int last = std::max (first + 1, (int) std::ceil (tempo.secondsToBar (lengthSeconds) - 1e-6));

    // drop sections entirely outside the audio, then stretch the outer ones
    std::vector<Section> kept;
    for (const auto& sct : sections)
        if (sct.endBar() > first && sct.startBar < last)
            kept.push_back (sct);
    if (kept.empty())
        kept.push_back (sections.front());
    // the first part reaches back to the start of the audio only if it already began before bar 1 (a
    // pick-up): a song that starts at bar 1 keeps starting there (no part before it appears by itself)
    const int from = kept.front().startBar < 0 ? first : std::max (first, kept.front().startBar);
    kept.front().lengthBars = kept.front().endBar() - from;
    kept.front().startBar = from;
    kept.back().lengthBars = last - kept.back().startBar;
    for (auto& sct : kept)
        sct.lengthBars = std::max (1, sct.lengthBars);
    sections = kept;
    syncArrangements();
}
void Song::removeLoopLane (int lane)
{
    if (lane < 0 || lane >= (int) loopLanes.size())
        return;
    loopLanes.erase (loopLanes.begin() + lane);
    for (auto& s : sections)
    {
        const uint32_t low = s.loopMask & ((1u << lane) - 1u);
        const uint32_t high = (s.loopMask >> (lane + 1)) << lane;
        s.loopMask = low | high;
    }
}

double guessLoopBpm (double seconds, double songBpm, const std::string& name, double beatsPerBar, int& bars)
{
    bars = 1;
    // "Shaker 96bpm", "tamb_120 BPM"
    std::string low;
    for (char c : name) low += (char) std::tolower ((unsigned char) c);
    const auto at = low.find ("bpm");
    if (at != std::string::npos)
    {
        size_t e = at;
        while (e > 0 && low[e - 1] == ' ') --e;
        size_t b = e;
        while (b > 0 && (std::isdigit ((unsigned char) low[b - 1]) || low[b - 1] == '.')) --b;
        if (b < e)
        {
            const double bpm = std::atof (low.substr (b, e - b).c_str());
            if (bpm >= 40.0 && bpm <= 260.0)
            {
                bars = std::max (1, (int) std::lround (seconds * bpm / (60.0 * beatsPerBar)));
                return bpm;
            }
        }
    }
    // otherwise: a whole number of bars, the tempo closest to the song
    double best = 0.0, bestDist = 1e9;
    for (int n : { 1, 2, 4, 8, 16 })
    {
        const double bpm = 60.0 * beatsPerBar * n / std::max (0.01, seconds);
        if (bpm < 40.0 || bpm > 260.0) continue;
        const double d = std::abs (std::log (bpm / std::max (1.0, songBpm)));
        if (d < bestDist) { bestDist = d; best = bpm; bars = n; }
    }
    return best > 0.0 ? best : songBpm;
}
int Song::relinkFiles (const std::function<std::string (const std::string&)>& fix)
{
    int changed = 0;
    auto one = [&] (std::string& path)
    {
        if (path.empty())
            return;
        auto now = fix (path);
        if (! now.empty() && now != path)
        {
            path = now;
            ++changed;
        }
    };
    for (auto& t : tracks)
        one (t.file);
    for (auto& v : versions)
        if (! v.generated) // rendered by the app: made again when missing
            for (auto& f : v.files)
                one (f);
    for (auto& l : loopLanes)
        one (l.file);
    one (padFile);
    return changed;
}
void Song::setBarOneAt (double seconds)
{
    const double barLength = tempo.barToSeconds (1.0) - tempo.barToSeconds (0.0);
    const double moved = seconds - tempo.firstBarSeconds();
    const int bars = barLength > 0.0 ? (int) std::lround (moved / barLength) : 0;
    tempo.setFirstBarSeconds (seconds);
    for (auto& sc : sections)
        sc.startBar -= bars; // the same audio, counted from the new bar 1
    removeBeforeBarOne();
}

int Song::removeBeforeBarOne()
{
    int changed = 0;
    for (size_t i = 0; i < sections.size();)
    {
        auto& sc = sections[i];
        if (sc.endBar() <= 0)
        {
            sections.erase (sections.begin() + (long) i);
            ++changed;
            continue;
        }
        if (sc.startBar < 0)
        {
            sc.lengthBars += sc.startBar;
            sc.startBar = 0;
            ++changed;
        }
        ++i;
    }
    if (changed > 0)
        syncArrangements();
    return changed;
}
} // namespace pbc
