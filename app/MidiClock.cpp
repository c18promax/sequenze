#include "MidiClock.h"
#include <cmath>

MidiClock::~MidiClock()
{
    stopTimer();
    const juce::ScopedLock sl (lock);
    if (wasPlaying)
        for (auto* o : outputs) o->sendMessageNow (juce::MidiMessage::midiStop());
    outputs.clear();
}

bool MidiClock::virtualPortSupported()
{
#if JUCE_MAC || JUCE_LINUX || JUCE_IOS
    return true;
#else
    return false; // Windows has no virtual MIDI ports without a third-party driver (e.g. loopMIDI)
#endif
}

void MidiClock::setOutputs (const juce::StringArray& identifiers, bool virtualPort)
{
    stopTimer();
    {
        const juce::ScopedLock sl (lock);
        outputs.clear();
        for (const auto& id : identifiers)
            if (auto o = juce::MidiOutput::openDevice (id))
                outputs.add (o.release());
       #if JUCE_MAC || JUCE_LINUX || JUCE_IOS
        if (virtualPort)
            if (auto o = juce::MidiOutput::createNewDevice ("Sequenze"))
                outputs.add (o.release());
       #else
        juce::ignoreUnused (virtualPort);
       #endif
        nextTickMs = 0.0;
    }
    if (! outputs.isEmpty())
        startTimer (1);
}

juce::StringArray MidiClock::openNames() const
{
    const juce::ScopedLock sl (lock);
    juce::StringArray names;
    for (auto* o : outputs) names.add (o->getName());
    return names;
}

void MidiClock::sendToAll (const juce::MidiMessage& m)
{
    for (auto* o : outputs) o->sendMessageNow (m);
}

void MidiClock::update (double bpm, bool playing, double beat)
{
    if (bpm > 1.0 && bpm < 999.0)
        tempo = bpm;
    if (playing == wasPlaying)
        return;
    wasPlaying = playing;

    const juce::ScopedLock sl (lock);
    if (playing)
    {
        // where we are, in 16th notes from the top (bar 1), then go
        const int sixteenths = juce::jmax (0, (int) std::floor (beat * 4.0 + 1e-6));
        if (sixteenths == 0)
            sendToAll (juce::MidiMessage::midiStart());
        else
        {
            sendToAll (juce::MidiMessage::songPositionPointer (juce::jmin (sixteenths, 16383)));
            sendToAll (juce::MidiMessage::midiContinue());
        }
        restart = true; // the next pulse right now, in phase with the start
    }
    else
        sendToAll (juce::MidiMessage::midiStop());
}

void MidiClock::hiResTimerCallback()
{
    const juce::ScopedLock sl (lock);
    if (outputs.isEmpty())
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (restart.exchange (false) || nextTickMs <= 0.0)
        nextTickMs = now;
    const double period = 60000.0 / (tempo.load() * 24.0);
    while (now >= nextTickMs)
    {
        sendToAll (juce::MidiMessage::midiClock());
        nextTickMs += period;
        if (now - nextTickMs > 100.0) // the computer stalled: don't fire a burst to catch up
            nextTickMs = now + period;
    }
}
