#pragma once
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>
#include <memory>
#include "Loudness.h"
#include <vector>

// Waveform overview of one stem: min/max per bucket, a couple of hundred KB per track.
struct PeakData
{
    int samplesPerBucket = 128;
    double sampleRate = 48000.0;
    std::vector<float> minimum, maximum; // normalised to -1..1 (per stem)
    // the same, eight buckets in one: for the whole song on the screen
    static constexpr int coarse = 8;
    std::vector<float> coarseMin, coarseMax;
    void makeCoarse();

    double durationSeconds() const { return (double) minimum.size() * samplesPerBucket / sampleRate; }
};

using StemPeaks = std::vector<std::shared_ptr<const PeakData>>; // same order as the active stems

struct StemLoudness
{
    float lufs = -100.0f, truePeak = -100.0f; // -100 = not measured
};

// Reads each file once in the background (low priority): overview, loudness and true peak of every stem, so
// changing a stem's role later needs no new analysis. The callback runs on the builder thread:
// marshal to the message thread yourself.
class PeakBuilder : public juce::Thread
{
public:
    using Callback = std::function<void (StemPeaks, std::vector<StemLoudness>)>;

    // cacheFolder: what is found out about a file is kept there (a couple of hundred KB), so a song that was
    // opened once opens again without reading its tracks: a song change costs nothing during a service.
    PeakBuilder (juce::StringArray filePaths, Callback onDone, juce::File cacheFolder = {});
    ~PeakBuilder() override;
    // what is known so far (null: not yet), first all that was already kept, then track by track: set it before starting
    Callback onProgress;

    void run() override;

private:
    struct Entry { std::shared_ptr<PeakData> peaks; StemLoudness loudness; };
    juce::File cacheFileFor (const juce::File& audio) const; // the name changes if the file changes
    static bool readCache (const juce::File&, Entry&);
    static void writeCache (const juce::File&, const Entry&);
    bool analyse (const juce::File&, Entry&); // false: asked to stop
    void trimCache() const;

    juce::StringArray files;
    Callback done;
    juce::File cache;
};
