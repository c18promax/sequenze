#pragma once
#include "VoiceCommands.h"
#include "VoiceRecognizer.h"
#include <atomic>
#include <functional>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_formats/juce_audio_formats.h>

// The voice commands: a microphone of its own (the card that plays is never reopened), listened to only
// while the pedal or the V key is held, and Whisper in the background. Off: nothing of this exists.
class VoiceInput : private juce::AudioIODeviceCallback, private juce::MidiInputCallback, private juce::Thread
{
public:
    using Answer = VoiceRecognizer::Answer;

    VoiceInput (juce::File model, juce::File recordings); // recordings: a folder for the takes, or File() for none
    ~VoiceInput() override;

    // the microphone, at the rate and buffer the main card already uses (the same card must not change them)
    juce::String open (const juce::String& device, int channel, double rate, int buffer);
    static juce::StringArray microphones();
    juce::StringArray channels() const;
    bool isOpen() const;
    juce::String deviceName() const { return devices.getAudioDeviceSetup().inputDeviceName; }
    float takeLevel() { return level.exchange (0.0f); }

    void press();
    void release (std::vector<pbc::VoiceCommand> vocabulary);
    bool held() const { return holding.load(); }
    bool thinking() const { return busy.load(); }
    bool modelLoaded() const { return ready.load(); }
    void setRecordings (juce::File folder) { const juce::ScopedLock l (lock); takes = std::move (folder); }

    // MIDI pedal or key, from any input: "cc 64" / "nota 36" ("" = none)
    void setPedal (const juce::String& p) { pedal = pedalCode (p); }
    void learnPedal() { learning = true; }
    bool isLearning() const { return learning.load(); }

    // all on the interface's thread
    std::function<void (bool)> onPedal;                 // down / up
    std::function<void (juce::String)> onPedalLearned;
    std::function<void (Answer)> onAnswer;

private:
    static int pedalCode (const juce::String&); // -1, a controller 0-127, a note 128-255
    void audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void run() override;
    void save (const std::vector<float>& x, double rate, const juce::String& name);

    static constexpr double maxSeconds = 6.0;
    juce::AudioDeviceManager devices;
    std::vector<std::unique_ptr<juce::MidiInput>> midi;
    juce::File modelFile, takes;
    juce::CriticalSection lock;

    std::vector<float> ring;               // written by the audio thread, read once the pedal is up
    std::atomic<juce::int64> written { 0 };
    juce::int64 from = 0;
    std::atomic<double> rate { 48000.0 };
    std::atomic<float> level { 0.0f };
    std::atomic<bool> holding { false }, busy { false }, ready { false }, learning { false };
    std::atomic<int> pedal { -1 };

    struct Job { juce::int64 from, to; std::vector<pbc::VoiceCommand> vocabulary; };
    std::unique_ptr<Job> job;
    juce::WeakReference<VoiceInput>::Master masterReference;
    friend class juce::WeakReference<VoiceInput>;
};
