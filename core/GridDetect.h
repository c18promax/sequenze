#pragma once
#include "TempoMap.h"
#include <cstdint>
#include <vector>

namespace pbc
{
// Finds the musical grid from a click track: tempo (with tempo changes), bar length and the first
// downbeat (the accented click: louder and/or higher pitched).
struct ClickOnset
{
    double time = 0.0;      // seconds
    float peak = 0.0f;      // linear
    float brightness = 0.0f; // zero-crossing rate just after the onset (higher = higher pitch)
};

std::vector<ClickOnset> detectClickOnsets (const float* mono, int64_t numSamples, double sampleRate);

struct GridResult
{
    bool ok = false;
    double bpm = 120.0;              // tempo at the first downbeat
    int beatsPerBar = 4;
    double firstDownbeat = 0.0;      // seconds: becomes bar 1
    std::vector<TempoChange> changes; // beats counted from the first downbeat
    std::vector<double> beats;       // every beat (clicks + beats filled in where the click is silent)
    bool accentFound = false;        // false: no accented click, bar 1 = first click (check by eye)
    double confidence = 0.0;         // 0..1, share of clicks that sit on the grid
};

GridResult fitGrid (const std::vector<ClickOnset>& onsets);
TempoMap tempoMapFromGrid (const GridResult& g);
} // namespace pbc
