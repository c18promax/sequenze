#pragma once
#include <functional>
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <optional>
#include <vector>

// What moves the app from outside: keys of the computer and one MIDI surface, each given to a command by hand
// (Key and MIDI buttons, as in Ableton Live).
struct Mapping
{
    juce::String target;            // "play", "t3.gain", "block.2"...
    bool midi = false;
    int key = 0;                    // JUCE key code, letters in capitals
    int channel = 1, number = 0;    // MIDI: 1-16, 0-127
    bool cc = false;                // a controller, else a note
    float lo = 0.0f, hi = 1.0f;     // faders and knobs: the stretch of their travel it moves in

    juce::String label() const;     // "A", "C1", "CC 20"
    bool sameControl (const Mapping& o) const { return midi == o.midi && (midi ? channel == o.channel && number == o.number && cc == o.cc : key == o.key); }

    // running state, not saved
    int last = -1;                  // the last value received
    juce::uint32 lastMs = 0;
    float lastPos = -1.0f, setTo = -1.0f; // pick-up
};

class ControlMap
{
public:
    std::vector<Mapping> all;
    Mapping* find (const juce::String& target, bool midi);
    void assign (Mapping m);        // in place of what that command had (the range stays)
    void remove (const juce::String& target, bool midi);
    juce::var toVar() const;
    void fromVar (const juce::var&);

    static int keyCode (const juce::KeyPress& k); // 0: not one that can be given (Space, Tab, Return, Esc, Cmd...)
    static std::optional<Mapping> fromMidi (const juce::MidiMessage&); // what to learn from this message
    // a button: is this message a press? (a pedal that sends 127 every time, or 127 and 0, or a note)
    static bool isPress (Mapping&, const juce::MidiMessage&, juce::uint32 nowMs);
    // a fader: where it goes (0-1), or nothing while it has not been picked up yet
    static std::optional<float> fader (Mapping&, int value, float now, bool pickUp);
};

// The one MIDI input that commands the app. The others are not even opened.
class ControlSurface : private juce::MidiInputCallback, private juce::AsyncUpdater
{
public:
    ControlSurface();
    ~ControlSurface() override;
    void choose (const juce::String& identifier, const juce::String& name); // "" = none
    bool connected() const { return input != nullptr; }
    std::function<void (const juce::MidiMessage&)> onMessage; // message thread

private:
    void look();                    // opens it when it appears, lets go when it is unplugged
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void handleAsyncUpdate() override;
    juce::String wantedId, wantedName, openId;
    std::unique_ptr<juce::MidiInput> input;
    juce::CriticalSection lock;
    std::vector<juce::MidiMessage> waiting;
    juce::MidiDeviceListConnection list;
};
