#include "TapGrid.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
void HitFinder::Track::process (const float* x, int n)
{
    for (int i = 0; i < n; ++i)
    {
        last += hp * (x[i] - last); // one-pole split
        const double h = x[i] - last;
        sumLow += last * last;
        sumHigh += h * h;
        ++count;
        if ((double) count >= (double) (low.size() + 1) * frame)
        {
            low.push_back ((float) std::sqrt (sumLow / frame));
            high.push_back ((float) std::sqrt (sumHigh / frame));
            sumLow = sumHigh = 0.0;
        }
    }
}

void HitFinder::add (const Track& t, float weight)
{
    if (rise.size() < t.low.size())
        rise.resize (t.low.size(), 0.0f);
    for (const auto* band : { &t.low, &t.high })
    {
        if (band->size() < 8)
            continue;
        std::vector<float> s (*band);
        const auto at = s.begin() + (long) (s.size() * 98 / 100);
        std::nth_element (s.begin(), at, s.end());
        const float loud = std::max (*at, 0.05f * *std::max_element (s.begin(), s.end()));
        if (loud < 1.0e-4f)
            continue;
        const auto& b = *band;
        for (size_t i = 4; i + 1 < b.size(); ++i)
        {
            const float before = std::max ({ b[i - 1], b[i - 2], b[i - 3], b[i - 4] });
            const float up = std::max (b[i], b[i + 1]) - before;
            if (up > 0.0f)
                rise[i] += weight * std::min (1.0f, up / loud);
        }
    }
}

std::vector<Hit> HitFinder::hits() const
{
    std::vector<Hit> out;
    const int n = (int) rise.size();
    if (n < 40)
        return out;
    std::vector<float> s (rise);
    const auto at = s.begin() + (long) (s.size() * 995 / 1000);
    std::nth_element (s.begin(), at, s.end());
    const float ref = *at;
    if (ref <= 1.0e-5f)
        return out;
    const int r = 16; // 40 ms: one hit
    for (int i = 0; i < n; ++i)
    {
        if (rise[(size_t) i] < ref * 0.25f)
            continue;
        bool top = true;
        for (int j = std::max (0, i - r); j <= std::min (n - 1, i + r) && top; ++j)
            if (rise[(size_t) j] > rise[(size_t) i] || (rise[(size_t) j] == rise[(size_t) i] && j < i))
                top = false;
        if (top) // the rise looks one frame ahead: the hit starts between this frame and the next
            out.push_back ({ (i + 0.5) * frameSeconds, std::min (1.0f, rise[(size_t) i] / ref) });
    }
    return out;
}

namespace
{
struct Line { double period, at; }; // one bar, and the time of the bar line in the middle of the window

double score (const std::vector<Hit>& h, size_t a, size_t b, const Line& l, int parts, double sigma)
{
    double sum = 0.0, all = 0.0;
    const double step = l.period / parts;
    for (size_t i = a; i < b; ++i)
    {
        const double p = (h[i].time - l.at) / step;
        const double d = (p - std::round (p)) * step / sigma;
        all += h[i].strength;
        if (d * d < 12.0)
            sum += h[i].strength * std::exp (-0.5 * d * d);
    }
    return all > 0.0 ? sum / all : 0.0;
}
} // namespace

TapGrid fitTaps (std::vector<double> taps, TimeSignature ts, const std::vector<Hit>& hits, double lengthSeconds)
{
    TapGrid g;
    std::sort (taps.begin(), taps.end());
    if (taps.size() < 3)
        return g;

    // the bar of every tap (a missed ONE leaves a hole)
    std::vector<double> gaps;
    for (size_t i = 1; i < taps.size(); ++i) gaps.push_back (taps[i] - taps[i - 1]);
    std::vector<double> sorted (gaps);
    std::sort (sorted.begin(), sorted.end());
    const double typical = sorted[sorted.size() / 2];
    if (typical < 0.3)
        return g;
    std::vector<std::pair<double, double>> pts { { 0.0, taps[0] } };
    double bar = 0.0;
    for (size_t i = 0; i < gaps.size(); ++i)
    {
        const double bars = std::round (gaps[i] / typical);
        if (bars < 1.0 || std::abs (gaps[i] / typical - bars) > 0.3)
            return g; // not a steady ONE
        bar += bars;
        pts.push_back ({ bar, taps[i + 1] });
    }
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    const double n = (double) pts.size();
    for (auto [x, y] : pts) { sx += x; sy += y; sxx += x * x; sxy += x * y; }
    const double period = (n * sxy - sx * sy) / (n * sxx - sx * sx);
    const double start = (sy - period * sx) / n;

    const double quarters = ts.numerator * 4.0 / ts.denominator;
    const int parts = ts.denominator == 8 ? ts.numerator : ts.numerator * 2; // eighths
    const int middleBar = (int) std::lround (bar / 2.0);
    Line best { period, start + middleBar * period };

    // the hits: first near the taps, then over a longer and longer stretch, so the tempo gets sharper
    auto range = [&hits] (double from, double to)
    {
        auto lo = std::lower_bound (hits.begin(), hits.end(), from, [] (const Hit& h, double t) { return h.time < t; });
        auto hi = std::lower_bound (lo, hits.end(), to, [] (const Hit& h, double t) { return h.time < t; });
        return std::pair<size_t, size_t> { (size_t) (lo - hits.begin()), (size_t) (hi - hits.begin()) };
    };
    const double step = period / parts;
    double half = std::max (3.0, bar / 2.0 + 2.0); // half window, in bars
    double tolPeriod = 0.05 / std::max (1.0, bar) * 1.5, tolAt = std::min (0.075, step * 0.4), sigma = std::min (0.018, step * 0.12);
    double first = 0.0, error = 0.05 / std::max (1.0, bar); // of the bar's length, in seconds
    for (int stage = 0; stage < 12; ++stage)
    {
        const auto [a, b] = range (best.at - half * period, best.at + half * period);
        if (b - a < 8)
        {
            if (stage == 0 && half * period < lengthSeconds) { half *= 1.6; continue; } // nothing here yet: a little further
            break;
        }
        Line win = best;
        double top = -1.0;
        const int np = 40, na = 40;
        for (int i = -np; i <= np; ++i)
            for (int j = -na; j <= na; ++j)
            {
                const Line l { best.period + tolPeriod * i / np, best.at + tolAt * j / na };
                // nearer to the hand is a little better: equal scores do not wander off
                const double s = score (hits, a, b, l, parts, sigma) * (1.0 - 0.05 * ((double) (i * i) / (np * np) + (double) (j * j) / (na * na)));
                if (s > top) { top = s; win = l; }
            }
        const double chance = 2.507 * sigma / step; // what hits scattered at random would score
        if (top < std::max (0.30, 1.6 * chance) || (g.refined && top < 0.7 * first))
            break; // no pulse, or the tempo is not steady that far
        if (! g.refined) first = top;
        g.refined = true;
        best = win;
        error = 0.010 / (2.0 * half);
        if (half * period > lengthSeconds)
            break;
        half *= 1.8;
        tolPeriod = 0.030 / half;
        tolAt = 0.020;
        sigma = std::min (0.010, step * 0.08);
    }

    // a song made with a sequencer has a round tempo: take it when it is within the error
    double bpm = 60.0 * quarters / best.period;
    const double tol = std::min (0.6, std::max (0.02, bpm * error / best.period * (g.refined ? 1.0 : 1.5)));
    for (double unit : { 1.0, 0.5 })
    {
        const double round = std::round (bpm / unit) * unit;
        if (std::abs (round - bpm) <= tol * unit) { bpm = round; break; }
    }
    if (bpm < 30.0 || bpm > 300.0)
        return g;
    const double exact = 60.0 * quarters / bpm;
    if (g.refined) // the tempo moved by a hair: the bar line once more, close to the taps
    {
        const auto [a, b] = range (best.at - half * period, best.at + half * period);
        double top = -1.0;
        Line win { exact, best.at };
        for (int j = -60; j <= 60; ++j)
        {
            const Line l { exact, best.at + 0.015 * j / 60.0 };
            const double s = score (hits, a, b, l, parts, 0.006);
            if (s > top) { top = s; win = l; }
        }
        best = win;
    }
    g.bpm = bpm;
    g.downbeat = best.at - middleBar * exact;
    g.ok = true;
    return g;
}
} // namespace pbc
