#pragma once
#include <cstdint>
#include <vector>

namespace pbc
{
struct TimeSignature
{
    int numerator = 4;
    int denominator = 4;
};

struct TempoChange
{
    double beat; // quarter-note beats from the first bar
    double bpm;
};

// Piecewise-constant tempo map. Everything in the app is expressed in bars;
// this class converts bars/beats <-> seconds <-> samples.
class TempoMap
{
public:
    TempoMap() { rebuild(); }
    explicit TempoMap (double bpm, TimeSignature ts = {}, double firstBarSeconds = 0.0);

    void setInitialBpm (double bpm);
    void addTempoChange (double beat, double bpm); // beat > 0
    void setTimeSignature (TimeSignature ts);
    void setFirstBarSeconds (double seconds); // time of the first downbeat

    double initialBpm() const { return initialBpm_; }
    const std::vector<TempoChange>& tempoChanges() const { return changes_; }
    void clearTempoChanges() { changes_.clear(); rebuild(); }
    double bpmAtBeat (double beat) const;
    TimeSignature timeSignature() const { return ts_; }
    double firstBarSeconds() const { return firstBar_; }
    double beatsPerBar() const; // in quarter notes

    double beatToSeconds (double beat) const;
    double secondsToBeat (double seconds) const;
    double barToSeconds (double bar) const { return beatToSeconds (bar * beatsPerBar()); }
    double secondsToBar (double seconds) const { return secondsToBeat (seconds) / beatsPerBar(); }

    int64_t barToSample (double bar, double sampleRate) const;

    // First bar boundary at or after (fromSample + minLeadSamples).
    int64_t nextBarBoundarySample (int64_t fromSample, double sampleRate, int64_t minLeadSamples = 0) const;

private:
    struct Segment
    {
        double startBeat;
        double bpm;
        double startSeconds; // relative to the first bar
    };

    void rebuild();

    std::vector<TempoChange> changes_;
    std::vector<Segment> segments_;
    double initialBpm_ = 120.0;
    TimeSignature ts_;
    double firstBar_ = 0.0;
};
} // namespace pbc
