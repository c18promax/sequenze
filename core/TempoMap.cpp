#include "TempoMap.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
TempoMap::TempoMap (double bpm, TimeSignature ts, double firstBarSeconds)
    : initialBpm_ (bpm > 0.0 ? bpm : 120.0), ts_ (ts), firstBar_ (firstBarSeconds)
{
    rebuild();
}

void TempoMap::setInitialBpm (double bpm)
{
    if (bpm > 0.0) { initialBpm_ = bpm; rebuild(); }
}

void TempoMap::addTempoChange (double beat, double bpm)
{
    if (bpm <= 0.0) return;
    if (beat <= 0.0) { setInitialBpm (bpm); return; }

    changes_.erase (std::remove_if (changes_.begin(), changes_.end(),
                                    [beat] (const TempoChange& c) { return c.beat == beat; }),
                    changes_.end());
    changes_.push_back ({ beat, bpm });
    std::sort (changes_.begin(), changes_.end(),
               [] (const TempoChange& a, const TempoChange& b) { return a.beat < b.beat; });
    rebuild();
}

void TempoMap::setTimeSignature (TimeSignature ts)
{
    if (ts.numerator > 0 && ts.denominator > 0) ts_ = ts;
}

void TempoMap::setFirstBarSeconds (double seconds) { firstBar_ = seconds; }

double TempoMap::beatsPerBar() const
{
    return ts_.numerator * 4.0 / ts_.denominator;
}

void TempoMap::rebuild()
{
    segments_.clear();
    segments_.push_back ({ 0.0, initialBpm_, 0.0 });
    for (const auto& c : changes_)
    {
        const auto& prev = segments_.back();
        const double startSeconds = prev.startSeconds + (c.beat - prev.startBeat) * 60.0 / prev.bpm;
        segments_.push_back ({ c.beat, c.bpm, startSeconds });
    }
}

double TempoMap::beatToSeconds (double beat) const
{
    if (beat <= 0.0)
        return firstBar_ + beat * 60.0 / segments_.front().bpm;

    size_t i = segments_.size() - 1;
    while (i > 0 && segments_[i].startBeat > beat) --i;
    const auto& s = segments_[i];
    return firstBar_ + s.startSeconds + (beat - s.startBeat) * 60.0 / s.bpm;
}

double TempoMap::secondsToBeat (double seconds) const
{
    const double t = seconds - firstBar_;
    if (t <= 0.0)
        return t * segments_.front().bpm / 60.0;

    size_t i = segments_.size() - 1;
    while (i > 0 && segments_[i].startSeconds > t) --i;
    const auto& s = segments_[i];
    return s.startBeat + (t - s.startSeconds) * s.bpm / 60.0;
}

int64_t TempoMap::barToSample (double bar, double sampleRate) const
{
    return static_cast<int64_t> (std::llround (barToSeconds (bar) * sampleRate));
}

int64_t TempoMap::nextBarBoundarySample (int64_t fromSample, double sampleRate, int64_t minLeadSamples) const
{
    const int64_t earliest = fromSample + minLeadSamples;
    double bar = std::ceil (secondsToBar (static_cast<double> (earliest) / sampleRate) - 1e-9);
    int64_t s = barToSample (bar, sampleRate);
    while (s < earliest)
    {
        bar += 1.0;
        s = barToSample (bar, sampleRate);
    }
    return s;
}
double TempoMap::bpmAtBeat (double beat) const
{
    double bpm = segments_.front().bpm;
    for (const auto& seg : segments_)
        if (seg.startBeat <= beat) bpm = seg.bpm;
    return bpm;
}
} // namespace pbc
