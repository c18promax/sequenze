#pragma once
#include "AppleSpeech.h"
#include "Ui.h"
#include "VoiceIntent.h"
#include "VoiceRecognizer.h"
#include <array>
#include <deque>
#include <juce_audio_utils/juce_audio_utils.h>

// "Sequenze Ascolto": a microphone always open, a name, a free sentence. This first version only writes what it
// would have done, with every recogniser it has, so they can be compared on real voices. It never touches Sequenze.
namespace ascolto
{
enum Engine { Apple = 0, Small, Medium, numEngines };
const char* engineName (int e);
juce::File modelFile (int engine);    // Small: the one Sequenze downloads
juce::File folder();                  // takes and list

struct Line
{
    juce::String time, heard, result;
    int engine = 0;
    bool command = false, named = false;
    int ms = 0;
};

class Listener : private juce::AudioIODeviceCallback, private juce::Thread
{
public:
    Listener();
    ~Listener() override;
    juce::StringArray microphones();
    juce::String open (const juce::String& device, int channel); // the problem, or nothing
    juce::StringArray channels() const;
    juce::String deviceName() const { return devices.getAudioDeviceSetup().inputDeviceName; }
    void set (const juce::String& name, std::array<bool, numEngines> on, bool saveTakes);
    juce::String engineState (int e) const; // empty: ready
    AppleSpeech& apple() { return appleSpeech; }
    float takeLevel() { return level.exchange (0.0f); }
    bool speaking() const { return talking.load(); }
    bool thinking() const { return busy.load(); }
    void sentenceForTest (std::vector<float> mono16k) { answer (std::move (mono16k)); }

    std::function<void (Line)> onLine; // on the interface's thread

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void run() override;
    void answer (std::vector<float> mono16k);

    juce::AudioDeviceManager devices;
    AppleSpeech appleSpeech;
    std::array<VoiceRecognizer, numEngines> whisper; // [Apple] unused
    std::array<std::atomic<bool>, numEngines> on {}, ready {};
    juce::CriticalSection lock;
    juce::String name { "console" };
    std::atomic<bool> save { false }, talking { false }, busy { false };
    std::atomic<float> level { 0.0f };
    std::atomic<double> rate { 48000.0 };
    std::vector<float> ring;
    juce::AbstractFifo fifo { 1 };
    JUCE_DECLARE_WEAK_REFERENCEABLE (Listener)
};

class View : public juce::Component, private juce::Timer, private juce::ListBoxModel
{
public:
    View();
    ~View() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void add (Line);
    Listener& ears() { return listener; }

private:
    void timerCallback() override;
    int getNumRows() override { return (int) lines.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool) override;
    void apply();
    void openMic();
    void load();
    void store();
    void download (int engine);

    struct Download;
    Listener listener;
    juce::TextEditor name;
    juce::ComboBox mic, channel;
    std::array<ui::IconButton, numEngines> engines;
    ui::IconButton takes, clear, keep; // keep: the audio of every sentence, only if asked
    juce::ListBox list;
    std::deque<Line> lines;
    std::unique_ptr<Download> loading;
    juce::String problem, last;
    juce::uint32 lastMs = 0;
    float shownLevel = 0.0f;
    int sentences = 0;
    std::array<int, numEngines> commands {};
    juce::TooltipWindow tips { this };
};
} // namespace ascolto
