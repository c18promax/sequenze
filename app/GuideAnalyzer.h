#pragma once
#include "Cues.h"
#include "GridDetect.h"
#include <atomic>
#include <functional>
#include <juce_audio_formats/juce_audio_formats.h>

// Background analysis of a newly imported multitrack:
//  1. the click track gives the grid (tempo, tempo changes, bar 1)
//  2. the guide track is transcribed (whisper.cpp, offline) and its cues ("Verse", "Chorus"...)
//     become the structure. Everything stays editable afterwards.
class GuideAnalyzer : public juce::Thread
{
public:
    struct Result
    {
        juce::String songId;
        bool gridOk = false;
        pbc::GridResult grid;
        pbc::TempoMap tempo;                 // from the grid
        std::vector<double> onsets;          // click times, for snapping
        bool transcribed = false;
        std::vector<pbc::TimedWord> words;
        juce::String note;                   // why something was skipped
    };
    using Done = std::function<void (Result)>;

    GuideAnalyzer (juce::String songId, juce::File clickFile, juce::File guideFile, juce::File modelFile,
                   juce::String language, Done onDone);
    ~GuideAnalyzer() override;

    void setMeter (pbc::TimeSignature ts, double chartBpm) { meterKnown = true; meter = ts; bpm = chartBpm; } // before starting
    void run() override;
    float progress() const { return progressValue.load(); }
    juce::String stage() const { const juce::ScopedLock l (lock); return stageText; }
    const juce::String& songId() const { return id; }

    static bool speechRecognitionAvailable();      // built with whisper.cpp
    static juce::File defaultModelFile();          // where the downloaded model lives
    static juce::String modelUrl();
    static constexpr int modelSizeMB = 57;

    // whisper on 16 kHz mono; returns words with times (seconds)
    static bool transcribe (const juce::File& model, const std::vector<float>& mono16k, const juce::String& language,
                            std::vector<pbc::TimedWord>& words, juce::String& error,
                            std::function<bool (float)> progress);

private:
    void setStage (const juce::String& s) { const juce::ScopedLock l (lock); stageText = s; }

    juce::String id;
    juce::File click, guide, model;
    juce::String lang;
    Done done;
    bool meterKnown = false;
    pbc::TimeSignature meter;
    double bpm = 0.0;
    std::atomic<float> progressValue { 0.0f };
    juce::CriticalSection lock;
    juce::String stageText;
};
