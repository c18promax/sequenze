#pragma once
#include "TempoMap.h"
#include <cstdint>
#include <vector>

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
    int sound = 6;          // ClickSound (ClickBase)
    bool accentOn = true;   // false: the first beat sounds like the others
    const struct ClickMask* mask = nullptr; // beats where the multitrack has its own click: silent here
};

// Which beats of a multitrack already have a click on its Click track (1 = yes). The app's click stays
// silent on those beats and plays where the song's click stops (free endings, parts without click).
struct ClickMask
{
    int64_t firstBeat = 0;            // beat number of on[0] (can be negative: before bar 1)
    std::vector<uint8_t> on;
    bool covers (int64_t beat) const
    {
        const int64_t i = beat - firstBeat;
        return i >= 0 && i < (int64_t) on.size() && on[(size_t) i] != 0;
    }
};

// framePeaks: the loudest sample of the click track in frames of frameSeconds each.
ClickMask detectClickBeats (const std::vector<float>& framePeaks, double frameSeconds, const TempoMap& tempo);

// ClickBase is last so saved settings keep their meaning; it is the default and listed first.
enum ClickSound : int { ClickBeep = 0, ClickWoodblock, ClickCowbell, ClickSticks, ClickHiHat, ClickDigital, ClickBase, clickSoundCount };
constexpr int clickSoundMenuOrder[] = { ClickBase, ClickBeep, ClickWoodblock, ClickCowbell, ClickSticks, ClickHiHat, ClickDigital };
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
