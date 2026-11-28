#include "Click.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
void ClickGenerator::render (const TempoMap& tempo, const ClickSettings& s, double sampleRate,
                             int64_t startSample, float* out, int numSamples)
{
    if (numSamples <= 0 || sampleRate <= 0.0)
        return;

    const int clickLength = static_cast<int> (0.030 * sampleRate);
    const int64_t endSample = startSample + numSamples;
    const double twoPi = 6.283185307179586;

    // 16th-note grid (a quarter note = 4 steps). Start from the last step that can still be ringing.
    const double firstBeat = tempo.secondsToBeat (static_cast<double> (startSample - clickLength) / sampleRate);
    int64_t k = static_cast<int64_t> (std::ceil (firstBeat * 4.0 - 1e-9));

    for (;; ++k)
    {
        const double beat = static_cast<double> (k) * 0.25;
        const int64_t clickStart = static_cast<int64_t> (std::llround (tempo.beatToSeconds (beat) * sampleRate));
        if (clickStart >= endSample)
            break;

        const int step = static_cast<int> (((k % 4) + 4) % 4);
        float gain = 0.0f;
        double freq = 1000.0;

        if (step == 0)
        {
            const double inBar = std::fmod (beat, tempo.beatsPerBar());
            const bool downbeat = std::fabs (inBar) < 1e-6 || std::fabs (inBar - tempo.beatsPerBar()) < 1e-6;
            gain = downbeat ? s.accent : s.quarter;
            freq = downbeat ? 1500.0 : 1000.0;
        }
        else if (step == 2) { gain = s.eighth;    freq = 800.0; }
        else                { gain = s.sixteenth; freq = 600.0; }

        if (gain <= 0.0f)
            continue;

        const int64_t from = std::max (clickStart, startSample);
        const int64_t to = std::min (clickStart + clickLength, endSample);
        for (int64_t i = from; i < to; ++i)
        {
            const double t = static_cast<double> (i - clickStart) / sampleRate;
            out[i - startSample] += static_cast<float> (gain * std::exp (-180.0 * t) * std::sin (twoPi * freq * t));
        }
    }
}
} // namespace pbc
