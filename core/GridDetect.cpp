#include "GridDetect.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace pbc
{
namespace
{
double median (std::vector<double> v)
{
    if (v.empty()) return 0.0;
    std::nth_element (v.begin(), v.begin() + (long) (v.size() / 2), v.end());
    return v[v.size() / 2];
}
} // namespace

std::vector<ClickOnset> detectClickOnsets (const float* x, int64_t n, double sr)
{
    std::vector<ClickOnset> out;
    if (n <= 0 || sr <= 0.0)
        return out;

    const int hop = std::max (16, (int) std::lround (sr * 0.001)); // 1 ms frames
    const int64_t frames = n / hop;
    std::vector<float> env ((size_t) frames, 0.0f);
    float globalMax = 0.0f;
    for (int64_t f = 0; f < frames; ++f)
    {
        float m = 0.0f;
        for (int i = 0; i < hop; ++i) m = std::max (m, std::abs (x[f * hop + i]));
        env[(size_t) f] = m;
        globalMax = std::max (globalMax, m);
    }
    if (globalMax < 1.0e-4f)
        return out;

    const float threshold = globalMax * 0.12f;        // about -18 dB under the loudest click
    const int64_t minGap = (int64_t) std::lround (0.09 * sr / hop);  // max ~ 660 clicks/min
    int64_t last = -minGap;
    float floorLevel = 0.0f;

    for (int64_t f = 1; f < frames; ++f)
    {
        floorLevel = 0.995f * floorLevel + 0.005f * env[(size_t) f - 1];
        if (env[(size_t) f] < threshold || env[(size_t) f] < 3.0f * floorLevel + 1.0e-5f || f - last < minGap)
            continue;
        if (env[(size_t) f - 1] >= threshold) // only rising edges
            continue;

        // exact onset: first sample over 20% of the click's peak
        const int64_t s0 = std::max<int64_t> (0, (f - 2) * hop);
        const int64_t s1 = std::min<int64_t> (n, s0 + (int64_t) (0.02 * sr));
        float pk = 0.0f;
        for (int64_t i = s0; i < s1; ++i) pk = std::max (pk, std::abs (x[i]));
        int64_t on = s0;
        for (int64_t i = s0; i < s1; ++i)
            if (std::abs (x[i]) > 0.2f * pk) { on = i; break; }

        const int64_t w1 = std::min<int64_t> (n, on + (int64_t) (0.012 * sr));
        int zc = 0;
        for (int64_t i = on + 1; i < w1; ++i)
            if ((x[i - 1] < 0.0f) != (x[i] < 0.0f)) ++zc;

        ClickOnset c;
        c.time = (double) on / sr;
        c.peak = pk;
        c.brightness = (float) zc / (float) std::max<int64_t> (1, w1 - on) * (float) sr;
        out.push_back (c);
        last = f;
    }
    return out;
}

GridResult fitGrid (const std::vector<ClickOnset>& on, int clicksPerBar)
{
    GridResult g;
    if (on.size() < 8)
        return g;

    // 1. beat period: median distance between clicks (in a plausible range)
    std::vector<double> iois;
    for (size_t i = 1; i < on.size(); ++i)
    {
        const double d = on[i].time - on[i - 1].time;
        if (d > 0.18 && d < 2.0) iois.push_back (d);
    }
    if (iois.size() < 6)
        return g;
    double period = median (iois);

    // 2. walk the clicks: each one is a beat; silent gaps become a whole number of beats
    struct Beat { double t; int click; }; // click: index in `on`, -1 = filled in
    std::vector<Beat> beats { { on[0].time, 0 } };
    int onGrid = 1;
    double localPeriod = period;
    for (size_t i = 1; i < on.size(); ++i)
    {
        const double d = on[i].time - beats.back().t;
        const double k = d / localPeriod;
        if (k < 0.7)
            continue;                              // a stray onset between two beats (subdivision, noise)
        const double kr = std::max (1.0, std::round (k));
        if (std::abs (k - kr) < 0.15)
            ++onGrid;
        for (int j = 1; j < (int) kr; ++j)         // fill the silent beats
            beats.push_back ({ beats.back().t + d / kr, -1 });
        beats.push_back ({ on[i].time, (int) i });
        if (kr == 1.0)
            localPeriod = 0.8 * localPeriod + 0.2 * d; // follows slow drifts and tempo changes
    }
    g.confidence = (double) onGrid / (double) on.size();

    // 3. tempo segments: a change when the local period moves by more than 1.2% for 4+ beats
    const size_t nb = beats.size();
    std::vector<double> per (nb, period);
    for (size_t i = 1; i < nb; ++i) per[i] = beats[i].t - beats[i - 1].t;
    per[0] = nb > 1 ? per[1] : period;

    std::vector<size_t> segStart { 0 };
    double segPeriod = median (std::vector<double> (per.begin() + 1, per.begin() + (long) std::min<size_t> (nb, 9)));
    for (size_t i = 1; i + 4 < nb; ++i)
    {
        std::vector<double> w (per.begin() + (long) i, per.begin() + (long) i + 4);
        const double m = median (w);
        bool allDiff = true;
        for (double v : w) if (std::abs (v - segPeriod) / segPeriod < 0.012) allDiff = false;
        if (allDiff && std::abs (m - segPeriod) / segPeriod > 0.012)
        {
            segStart.push_back (i - 1); // the beat where the new tempo starts
            segPeriod = m;
            i += 3;
        }
    }

    // 4. bar length and downbeat from the accents (z-scores of level and pitch)
    std::vector<double> score (nb, 0.0);
    {
        double mp = 0, mb = 0, sp = 0, sb = 0; int cnt = 0;
        for (const auto& b : beats) if (b.click >= 0) { mp += on[(size_t) b.click].peak; mb += on[(size_t) b.click].brightness; ++cnt; }
        mp /= cnt; mb /= cnt;
        for (const auto& b : beats) if (b.click >= 0)
        {
            sp += std::pow (on[(size_t) b.click].peak - mp, 2.0);
            sb += std::pow (on[(size_t) b.click].brightness - mb, 2.0);
        }
        sp = std::sqrt (sp / cnt); sb = std::sqrt (sb / cnt);
        for (size_t i = 0; i < nb; ++i)
            if (beats[i].click >= 0)
            {
                const auto& c = on[(size_t) beats[i].click];
                score[i] = (sp > 1e-6 ? (c.peak - mp) / sp : 0.0) + (sb > 1.0 ? (c.brightness - mb) / sb : 0.0);
            }
    }
    double bestSep = 0.0;
    int bestBpb = 4, bestPhase = 0;
    for (int bpb : clicksPerBar > 0 ? std::vector<int> { clicksPerBar } : std::vector<int> { 4, 3, 6, 2 })
        for (int ph = 0; ph < bpb; ++ph)
        {
            double a = 0, o = 0; int na = 0, no = 0;
            for (size_t i = 0; i < nb; ++i)
            {
                if (beats[i].click < 0) continue;
                if ((int) (i % (size_t) bpb) == ph) { a += score[i]; ++na; } else { o += score[i]; ++no; }
            }
            if (na < 2 || no < 2) continue;
            double sep = a / na - o / no;
            if (clicksPerBar == 0 && (bpb == 2 || bpb == 6)) sep -= 0.25; // prefer 4/4 and 3/4 when equally good
            if (sep > bestSep + 1e-9) { bestSep = sep; bestBpb = bpb; bestPhase = ph; }
        }
    g.accentFound = bestSep > 1.0;
    if (! g.accentFound) { bestBpb = 4; bestPhase = 0; }
    // an accent every 2 beats is almost always a 4/4 click that also marks beat 3:
    // 2/4 only if chosen by hand (the downbeat stays on the first accent)
    if (bestBpb == 2) bestBpb = 4;
    if (clicksPerBar > 0) bestBpb = clicksPerBar;
    g.beatsPerBar = bestBpb;

    const size_t first = (size_t) bestPhase;
    g.firstDownbeat = beats[first].t;
    for (const auto& b : beats) g.beats.push_back (b.t);

    // 5. tempo of each segment by least squares over its beats (sub-millisecond accuracy)
    auto fitPeriod = [&] (size_t a, size_t b)
    {
        const size_t n = b - a;
        if (n < 2) return period;
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (size_t i = a; i < b; ++i)
        {
            const double x = (double) (i - a), y = beats[i].t;
            sx += x; sy += y; sxx += x * x; sxy += x * y;
        }
        return (n * sxy - sx * sy) / (n * sxx - sx * sx);
    };
    segStart.push_back (nb);
    for (size_t s = 0; s + 1 < segStart.size(); ++s)
    {
        const size_t a = segStart[s], b = std::min (nb, segStart[s + 1] + 1);
        const double bpm = 60.0 / fitPeriod (a, b);
        if (s == 0)
            g.bpm = bpm;
        else
        {
            const double beatFromDownbeat = (double) a - (double) first;
            if (beatFromDownbeat > 0.0)
                g.changes.push_back ({ beatFromDownbeat, bpm });
            else
                g.bpm = bpm;
        }
    }
    g.ok = true;
    return g;
}

GridResult fitGridInMeter (const std::vector<ClickOnset>& on, TimeSignature ts, double chartBpm, TempoMap& tempo)
{
    const auto any = fitGrid (on);
    if (! any.ok) return any;
    // the length of a click in quarters; every bar must hold a whole number of them
    double unit = 4.0 / ts.denominator, best = 1.0e9;
    const double quarters = ts.numerator * 4.0 / ts.denominator;
    for (double u : { 0.5, 1.0, 1.5 })
    {
        if (u == 1.5 && ! ts.compound()) continue;
        if (u == 0.5 && ts.denominator != 8 && chartBpm <= 0.0) continue;
        const double perBar = quarters / u;
        if (std::abs (perBar - std::round (perBar)) > 1.0e-9) continue;
        // without a BPM: eighths up to 0.65 s apart, else dotted quarters
        const double cost = chartBpm > 0.0 ? std::abs (std::log (any.bpm * u / chartBpm))
                          : ts.compound() ? (u == (any.bpm > 92.0 ? 0.5 : 1.5) ? 0.0 : 1.0) : std::abs (u - 4.0 / ts.denominator);
        if (cost < best - 1.0e-9) { best = cost; unit = u; }
    }
    auto g = fitGrid (on, (int) std::lround (quarters / unit));
    tempo = TempoMap (g.bpm * unit, ts, g.firstDownbeat);
    for (const auto& c : g.changes)
        tempo.addTempoChange (c.beat * unit, c.bpm * unit);
    return g;
}

TempoMap tempoMapFromGrid (const GridResult& g)
{
    TempoMap t (g.bpm, { g.beatsPerBar == 6 ? 6 : g.beatsPerBar, g.beatsPerBar == 6 ? 8 : 4 }, g.firstDownbeat);
    for (const auto& c : g.changes)
        t.addTempoChange (c.beat * (g.beatsPerBar == 6 ? 0.5 : 1.0), c.bpm * (g.beatsPerBar == 6 ? 0.5 : 1.0));
    if (g.beatsPerBar == 6) t.setInitialBpm (g.bpm * 0.5); // 6/8: clicks are eighths, tempo in quarters
    return t;
}
} // namespace pbc
