#pragma once
#include "TempoMap.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace pbc
{
// A hit found in the music (drums, percussion, or everything when there is no click track).
struct Hit { double time = 0.0; float strength = 0.0f; };

// Finds the hits of a whole song, all its tracks together: one Track per file, fed in blocks.
class HitFinder
{
public:
    static constexpr double frameSeconds = 0.0025;

    class Track
    {
    public:
        explicit Track (double sampleRate) : frame (sampleRate * frameSeconds), hp (std::min (0.5, 5800.0 / sampleRate)) {}
        void process (const float* mono, int n);
    private:
        friend class HitFinder;
        double frame, hp, last = 0.0, sumLow = 0.0, sumHigh = 0.0;
        int64_t count = 0;
        std::vector<float> low, high; // level per frame, under and over about 1 kHz
    };
    void add (const Track& t, float weight); // drums and percussion weigh more than pads and voices
    std::vector<Hit> hits() const;

private:
    std::vector<float> rise;
};

// The grid of a song without a click track, from the ONE of some bars tapped by hand while it plays.
// The taps give tempo and downbeat; the hits of the music (if any) take away the error of the hand.
struct TapGrid
{
    bool ok = false;
    bool refined = false;       // the hits agreed: precise. false: the taps alone
    double bpm = 120.0;         // in quarter notes
    double downbeat = 0.0;      // seconds: the first tapped ONE
};
TapGrid fitTaps (std::vector<double> taps, TimeSignature ts, const std::vector<Hit>& hits, double lengthSeconds);
} // namespace pbc
