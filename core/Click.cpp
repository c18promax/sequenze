#include "Click.h"
#include "ClickSamples.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
const char* clickSoundName (int sound)
{
    switch (sound)
    {
        case ClickWoodblock: return "Legnetto";
        case ClickCowbell:   return "Campanaccio";
        case ClickSticks:    return "Bacchette";
        case ClickHiHat:     return "Hi-hat";
        case ClickDigital:   return "Bip digitale";
        case ClickBase:      return "Base";
        default:             return "Classico";
    }
}

namespace
{
double clickLengthSeconds (int sound)
{
    switch (sound)
    {
        case ClickCowbell: return 0.16;
        case ClickHiHat:   return 0.08;
        case ClickWoodblock: return 0.06;
        case ClickBase:      return 0.02;
        default:           return 0.03;
    }
}

// deterministic noise from the sample index inside the hit (the click stays stateless)
float noiseAt (int64_t n)
{
    uint32_t x = (uint32_t) (n * 2654435761u) ^ 0x9e3779b9u;
    x ^= x >> 15; x *= 0x2c1b3c6du; x ^= x >> 12; x *= 0x297a2d39u; x ^= x >> 15;
    return (float) (x >> 8) / 8388608.0f - 1.0f;
}

// one sample of a hit. level: 0 = accent, 1 = beat, 2 = 1/8, 3 = 1/16
double voice (int sound, int level, int64_t n, double sr)
{
    const double t = (double) n / sr;
    const double twoPi = 6.283185307179586;
    const double up = level == 0 ? 1.0 : (level == 1 ? 0.75 : (level == 2 ? 0.6 : 0.5)); // pitch per level
    switch (sound)
    {
        case ClickBase:
        {
            // the recorded hits (48 kHz), read at the device rate; 1/8 and 1/16 use the beat, softer
            const float* h = level == 0 ? clicksamples::baseAccent : clicksamples::baseBeat;
            const int len = level == 0 ? clicksamples::baseAccentLength : clicksamples::baseBeatLength;
            const double pos = (double) n * clicksamples::rate / sr;
            const int i = (int) pos;
            if (i < 0 || i + 1 >= len)
                return 0.0;
            const double f = pos - (double) i;
            return (h[i] * (1.0 - f) + h[i + 1] * f) * (level >= 2 ? 0.7 : 1.0);
        }
        case ClickWoodblock:
            return std::exp (-70.0 * t) * (0.7 * std::sin (twoPi * 2400.0 * up * t) + 0.3 * std::sin (twoPi * 3350.0 * up * t))
                 + std::exp (-900.0 * t) * 0.4 * noiseAt (n);
        case ClickCowbell:
        {
            const double a = std::sin (twoPi * 587.0 * (0.8 + 0.2 * up) * t), b = std::sin (twoPi * 845.0 * (0.8 + 0.2 * up) * t);
            const double sq = std::tanh (3.0 * (a + b)); // metallic
            return 0.6 * sq * std::exp (-22.0 * t);
        }
        case ClickSticks:
            return std::exp (-260.0 * t) * (0.6 * std::sin (twoPi * 3200.0 * up * t) + 0.5 * (noiseAt (n) - noiseAt (n - 1)) * 0.5);
        case ClickHiHat:
        {
            const double hp = noiseAt (n) - noiseAt (n - 1);  // bright noise
            return 0.5 * hp * std::exp ((level == 0 ? -45.0 : -75.0) * t);
        }
        case ClickDigital:
        {
            const double f = 1000.0 * (level == 0 ? 2.0 : 1.0) * (level >= 2 ? 0.8 : 1.0);
            return (std::sin (twoPi * f * t) >= 0.0 ? 0.45 : -0.45) * (t < 0.018 ? 1.0 : 0.0);
        }
        default:
        {
            const double f = level == 0 ? 1500.0 : (level == 1 ? 1000.0 : (level == 2 ? 800.0 : 600.0));
            return std::exp (-180.0 * t) * std::sin (twoPi * f * t);
        }
    }
}
} // namespace

void ClickGenerator::render (const TempoMap& tempo, const ClickSettings& s, double sampleRate,
                             int64_t startSample, float* out, int numSamples)
{
    if (numSamples <= 0 || sampleRate <= 0.0)
        return;

    const int clickLength = static_cast<int> (clickLengthSeconds (s.sound) * sampleRate);
    const int64_t endSample = startSample + numSamples;

    // 16th-note grid (a quarter note = 4 steps). Start from the last step that can still be ringing.
    const double firstBeat = tempo.secondsToBeat (static_cast<double> (startSample - clickLength) / sampleRate);
    int64_t k = static_cast<int64_t> (std::ceil (firstBeat * 4.0 - 1e-9));

    const auto ts = tempo.timeSignature();
    const int64_t perBar = std::max<int64_t> (1, std::llround (tempo.beatsPerBar() * 4.0));

    for (;; ++k)
    {
        const double beat = static_cast<double> (k) * 0.25;
        const int64_t clickStart = static_cast<int64_t> (std::llround (tempo.beatToSeconds (beat) * sampleRate));
        if (clickStart >= endSample)
            break;

        const auto r = static_cast<int> (((k % perBar) + perBar) % perBar); // 16ths from the bar line
        const int step = ts.denominator == 8 ? (r % 2) * 3 : r % 4;
        float gain = 0.0f;
        int level = 1;

        if (step == 0)
        {
            const bool downbeat = s.accentOn && r == 0;
            gain = downbeat ? s.accent : s.quarter;
            level = downbeat ? 0 : 1;
            if (ts.compound() && r % 6 != 0) // 6/8: ONE two three FOUR five six
            {
                gain = s.eighth > 0.0f || ts.slow ? s.eighth : s.quarter * 0.55f;
                level = 2;
            }
        }
        else if (step == 2) { gain = s.eighth;    level = 2; }
        else                { gain = s.sixteenth; level = 3; }

        if (gain <= 0.0f)
            continue;
        if (s.mask != nullptr && s.mask->covers ((int64_t) std::floor (beat + 1e-9)))
            continue; // the song plays its own click on this beat

        const int64_t from = std::max (clickStart, startSample);
        const int64_t to = std::min (clickStart + clickLength, endSample);
        for (int64_t i = from; i < to; ++i)
            out[i - startSample] += static_cast<float> (gain * voice (s.sound, level, i - clickStart, sampleRate));
    }
}
ClickMask detectClickBeats (const std::vector<float>& framePeaks, double frameSeconds, const TempoMap& tempo)
{
    ClickMask m;
    if (framePeaks.empty() || frameSeconds <= 0.0)
        return m;
    const float loudest = *std::max_element (framePeaks.begin(), framePeaks.end());
    if (loudest < 1.0e-4f)
        return m; // a silent click track: the app's click plays everywhere
    const float threshold = loudest * 0.12f; // about -18 dB under the loudest hit

    const double length = (double) framePeaks.size() * frameSeconds;
    const auto first = (int64_t) std::floor (tempo.secondsToBeat (0.0));
    const auto last = (int64_t) std::ceil (tempo.secondsToBeat (length));
    m.firstBeat = first;
    m.on.assign ((size_t) std::max<int64_t> (0, last - first + 1), 0);

    auto loudIn = [&] (double from, double to)
    {
        const auto a = (int64_t) std::max (0.0, std::floor (from / frameSeconds));
        const auto b = (int64_t) std::min ((double) framePeaks.size(), std::ceil (to / frameSeconds));
        for (int64_t i = a; i < b; ++i)
            if (framePeaks[(size_t) i] >= threshold)
                return true;
        return false;
    };
    for (int64_t b = first; b <= last; ++b)
    {
        const double t = tempo.beatToSeconds ((double) b);
        if (loudIn (t - 0.035, t + 0.035)) // a hit on this beat (hits between beats are 8ths, not counted alone)
            m.on[(size_t) (b - first)] = 1;
    }
    // a song click playing half notes or with a beat left out: fill holes of up to 2 beats
    for (size_t i = 0; i < m.on.size(); ++i)
    {
        if (m.on[i] != 0)
            continue;
        size_t j = i;
        while (j < m.on.size() && m.on[j] == 0) ++j;
        if (i > 0 && j < m.on.size() && j - i <= 2)
            for (size_t k = i; k < j; ++k) m.on[k] = 1;
        i = j;
    }
    return m;
}
} // namespace pbc
