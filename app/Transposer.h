#pragma once
#include <atomic>
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_core/juce_core.h>

// Renders a key version of a song in the background, before the service: only the pitched stems
// (music, vocals) are shifted, with Rubber Band in offline (best quality) mode, and written as FLAC
// into a cache folder that can be deleted at any time. Live playback then reads normal files.
class Transposer : public juce::Thread
{
public:
    struct Job
    {
        juce::Array<juce::File> inputs;   // one per track; a non-existent File = keep the original
        juce::Array<bool> formants;       // preserve formants (vocals)
        juce::StringArray outputNames;    // file name (without extension) for each rendered track
        int semitones = 0;
        juce::File outFolder;
    };
    // outputs[i] is the rendered file for track i, or empty when the original is kept.
    using Done = std::function<void (bool ok, juce::String message, juce::StringArray outputs)>;

    Transposer (Job job, Done onDone);
    ~Transposer() override;

    float progress() const { return progressValue.load(); }
    void run() override;

    // Offline pitch shift of one file (same length, same timing). progress returns false to cancel.
    // Time-stretch (pitch unchanged) of a loop to exactly outLength samples, seamless when repeated.
    static bool stretchLoop (const juce::AudioBuffer<float>& loop, double sampleRate, int outLength, juce::AudioBuffer<float>& out);

    static bool transposeFile (const juce::File& in, const juce::File& out, int semitones, bool preserveFormants,
                               const std::function<bool (float)>& progress, juce::String& error);

private:
    Job job;
    Done done;
    std::atomic<float> progressValue { 0.0f };
};
