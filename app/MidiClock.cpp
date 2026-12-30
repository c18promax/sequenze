#include "MidiClock.h"
#include <cmath>

MidiClock::~MidiClock()
{
    stopTimer();
    const juce::ScopedLock sl (lock);
    if (running)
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
            if (auto o = juce::MidiOutput::createNewDevice (PBC_APP_NAME))
                outputs.add (o.release());
       #else
        juce::ignoreUnused (virtualPort);
       #endif
        freeNextMs = 0.0;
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
    if (testSink) testSink (m, juce::Time::getMillisecondCounterHiRes());
}

void MidiClock::update (double bpm, bool playing, double beat, double timeMs)
{
    if (bpm > 1.0 && bpm < 999.0)
        tempo = bpm;

    const juce::ScopedLock sl (lock);
    if (playing && ! wasPlaying)
    {
        // where we are, in 16th notes from the top (bar 1); Start / Continue goes out when the audio
        // gets there (after the output latency)
        startSixteenths = juce::jmax (0, (int) std::floor (beat * 4.0 + 1e-6));
        shift = 0.0;
        startBeat = startSixteenths / 4.0;
        startPending = true;
        running = false;
        ticks = (int64_t) startSixteenths * 6;
    }
    else if (playing && running)
    {
        // a jump (section, arrangement, click first -> sequence): keep the pulses going, in phase
        const double predicted = anchorBeat + shift + (timeMs - anchorMs) * anchorBpm / 60000.0;
        const double now = beat + shift;
        const double d = now - predicted;
        if (std::abs (d) > 0.5)
            shift -= std::round (d); // whole beats: jumps land on the beat grid
    }
    if (playing)
    {
        anchorMs = timeMs;
        anchorBeat = beat;
        anchorBpm = bpm > 1.0 ? bpm : anchorBpm;
    }
    wantPlaying = playing;
    wasPlaying = playing;
}

void MidiClock::hiResTimerCallback()
{
    const juce::ScopedLock sl (lock);
    if (outputs.isEmpty() && ! testSink)
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();

    if (! wantPlaying)
    {
        if (running || startPending)
        {
            if (running)
                sendToAll (juce::MidiMessage::midiStop());
            running = false;
            startPending = false;
            freeNextMs = now;
        }
        // stopped: pulses at the song's tempo, so pedals and arpeggiators keep it
        const double period = 60000.0 / (tempo.load() * 24.0);
        if (freeNextMs <= 0.0 || now - freeNextMs > 100.0)
            freeNextMs = now;
        while (now >= freeNextMs)
        {
            sendToAll (juce::MidiMessage::midiClock());
            freeNextMs += period;
        }
        return;
    }

    // the beat the listener hears now: the rendered beat, delayed by the output latency
    const double target = anchorBeat + shift + (now - delayMs.load() - anchorMs) * anchorBpm / 60000.0;

    if (startPending)
    {
        if (target + 1e-9 < startBeat)
            return; // not there yet
        if (startSixteenths == 0)
            sendToAll (juce::MidiMessage::midiStart());
        else
        {
            sendToAll (juce::MidiMessage::songPositionPointer (juce::jmin (startSixteenths, 16383)));
            sendToAll (juce::MidiMessage::midiContinue());
        }
        startPending = false;
        running = true;
    }
    if (! running)
        return;

    const auto due = (int64_t) std::floor (target * 24.0 + 1e-6);
    if (due - ticks > 48)
        ticks = due - 1; // the computer stalled: no burst of pulses, just carry on
    while (ticks <= due)
    {
        sendToAll (juce::MidiMessage::midiClock());
        ++ticks;
    }
}
