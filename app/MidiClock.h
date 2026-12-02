#pragma once
#include <atomic>
#include <juce_audio_devices/juce_audio_devices.h>

// MIDI Clock out (24 pulses per quarter note) for MainStage, a Helix, drum machines...
//  - the pulses run on their own high-resolution timer, at the tempo the owner reports (~30 times a second)
//  - Start / Continue (with the Song Position Pointer) when playback starts, Stop when it stops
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
    // tempo now, transport, and where we are in quarter notes (for the Song Position Pointer)
    void update (double bpm, bool playing, double beat);

    static bool virtualPortSupported();

private:
    void hiResTimerCallback() override;
    void sendToAll (const juce::MidiMessage& m);

    juce::CriticalSection lock;
    juce::OwnedArray<juce::MidiOutput> outputs;
    std::atomic<double> tempo { 120.0 };
    std::atomic<bool> restart { false };
    double nextTickMs = 0.0;
    bool wasPlaying = false;
};
