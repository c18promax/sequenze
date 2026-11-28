#pragma once
#include "TempoMap.h"
#include <cstdint>

namespace pbc
{
// Gains of the click voices, like the Click / Accent / 1/4 / 1/8 / 1/16 faders in Playback.
// 0 = that voice is off.
struct ClickSettings
{
    float accent = 1.0f;    // first beat of the bar
    float quarter = 0.7f;   // other beats
    float eighth = 0.0f;
    float sixteenth = 0.0f;
    int sound = 0;          // ClickSound
    bool accentOn = true;   // false: the first beat sounds like the others
};

enum ClickSound : int { ClickBeep = 0, ClickWoodblock, ClickCowbell, ClickSticks, ClickHiHat, ClickDigital, clickSoundCount };
const char* clickSoundName (int sound);

// Synthesised click (no audio files). Stateless: the output depends only on the sample
// position, so any block splitting and any section jump gives the same result.
class ClickGenerator
{
public:
    // Adds the click for samples [startSample, startSample + numSamples) to out.
    static void render (const TempoMap& tempo, const ClickSettings& settings, double sampleRate,
                        int64_t startSample, float* out, int numSamples);
};
} // namespace pbc
