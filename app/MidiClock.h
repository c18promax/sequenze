#pragma once
#include <atomic>
#include <functional>
#include <juce_audio_devices/juce_audio_devices.h>

// MIDI Clock out (24 pulses per quarter note) for MainStage, a Helix, drum machines...
//  - the owner reports ~30 times a second where the audio is (the beat being rendered, and when);
//    the pulses run on a high-resolution timer locked to that position, so they never drift from the
//    audio, and they are delayed by the audio output latency so they line up with what is heard
//  - Start / Continue (with the Song Position Pointer) when playback starts, Stop when it stops
//  - jumps (sections, arrangements, click first -> sequence) keep the pulses continuous
//  - while stopped the pulses go on at the song's tempo, so pedals keep the tempo between songs
// Outputs: any MIDI output of the computer, and (Mac) a virtual port "Sequenze" other apps can read.
class MidiClock : private juce::HighResolutionTimer
{
public:
    MidiClock() = default;
    ~MidiClock() override;

    // message thread
    void setOutputs (const juce::StringArray& identifiers, bool virtualPort);
    juce::StringArray openNames() const;
    // tempo now, transport, and the beat (quarter notes from bar 1) being rendered at timeMs
    void update (double bpm, bool playing, double beat, double timeMs);
    // how much later than the audio being rendered the pulses go out (output latency of this app minus
    // the latency of the receiving app, plus a manual correction)
    void setDelayMs (double ms) { delayMs = ms; }

    static bool virtualPortSupported();
    // tests: every message goes here too (and the timer runs even with no outputs)
    void setTestSink (std::function<void (const juce::MidiMessage&, double ms)> f) { const juce::ScopedLock sl (lock); testSink = std::move (f); startTimer (1); }

private:
    void hiResTimerCallback() override;
    void sendToAll (const juce::MidiMessage& m);

    juce::CriticalSection lock;
    juce::OwnedArray<juce::MidiOutput> outputs;
    std::function<void (const juce::MidiMessage&, double)> testSink;
    std::atomic<double> tempo { 120.0 };
    std::atomic<double> delayMs { 0.0 };

    // shared with the timer thread (under lock)
    bool wantPlaying = false;
    double anchorMs = 0.0, anchorBeat = 0.0, anchorBpm = 120.0;
    double shift = 0.0;          // continuous beat = song beat + shift (absorbs jumps)
    bool startPending = false;
    double startBeat = 0.0;      // continuous beat where Start / Continue goes out
    int startSixteenths = 0;
    // timer thread
    bool running = false;        // Start sent
    int64_t ticks = 0;           // pulses sent since the start (continuous beat = ticks / 24)
    double freeNextMs = 0.0;     // stopped: free-running pulses
    bool wasPlaying = false;     // message thread
};
