#pragma once
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <memory>
#include "Loudness.h"
#include <vector>

// Waveform overview of one stem: min/max per bucket, a few tens of KB per track.
struct PeakData
{
    int samplesPerBucket = 512;
    double sampleRate = 48000.0;
    std::vector<float> minimum, maximum; // normalised to -1..1 (per stem)

    double durationSeconds() const { return (double) minimum.size() * samplesPerBucket / sampleRate; }
};

using StemPeaks = std::vector<std::shared_ptr<const PeakData>>; // same order as the active stems

struct StemLoudness
{
    float lufs = -100.0f, truePeak = -100.0f; // -100 = not measured
};

// Reads each file once in the background (low priority). The callback runs on the builder thread:
// marshal to the message thread yourself.
class PeakBuilder : public juce::Thread
{
public:
    using Callback = std::function<void (StemPeaks, std::vector<StemLoudness>)>;

    // measure[i]: also measure loudness + true peak of file i (click / guide stems)
    PeakBuilder (juce::StringArray filePaths, std::vector<bool> measure, Callback onDone);
    ~PeakBuilder() override;

    void run() override;

private:
    juce::StringArray files;
    std::vector<bool> measureFlags;
    Callback done;
};
