#include "Controls.h"

juce::String Mapping::label() const
{
    if (! midi) return juce::KeyPress (key).getTextDescription().toUpperCase();
    return cc ? "CC " + juce::String (number) : juce::MidiMessage::getMidiNoteName (number, true, true, 3);
}

Mapping* ControlMap::find (const juce::String& target, bool midi)
{
    for (auto& m : all)
        if (m.midi == midi && m.target == target) return &m;
    return nullptr;
}

void ControlMap::assign (Mapping m)
{
    if (auto* old = find (m.target, m.midi))
    {
        m.lo = old->lo;
        m.hi = old->hi;
        *old = m;
    }
    else all.push_back (m);
}

void ControlMap::remove (const juce::String& target, bool midi)
{
    all.erase (std::remove_if (all.begin(), all.end(), [&] (const Mapping& m) { return m.midi == midi && m.target == target; }), all.end());
}

juce::var ControlMap::toVar() const
{
    juce::Array<juce::var> list;
    for (const auto& m : all)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("target", m.target);
        if (m.midi)
        {
            o->setProperty (m.cc ? "cc" : "note", m.number);
            o->setProperty ("channel", m.channel);
            if (m.lo != 0.0f || m.hi != 1.0f) { o->setProperty ("min", m.lo); o->setProperty ("max", m.hi); }
        }
        else o->setProperty ("key", m.key);
        list.add (juce::var (o));
    }
    return list;
}

void ControlMap::fromVar (const juce::var& v)
{
    all.clear();
    if (const auto* list = v.getArray())
        for (const auto& o : *list)
        {
            Mapping m;
            m.target = o["target"].toString();
            if (o.hasProperty ("key")) m.key = (int) o["key"];
            else
            {
                m.midi = true;
                m.cc = o.hasProperty ("cc");
                m.number = juce::jlimit (0, 127, (int) o[m.cc ? "cc" : "note"]);
                m.channel = juce::jlimit (1, 16, (int) o["channel"]);
                if (o.hasProperty ("min")) { m.lo = juce::jlimit (0.0f, 1.0f, (float) o["min"]); m.hi = juce::jlimit (0.0f, 1.0f, (float) o["max"]); }
            }
            if (m.target.isNotEmpty() && (m.midi || m.key != 0)) assign (m);
        }
}

int ControlMap::keyCode (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    int c = k.getKeyCode();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown() || c == 0) return 0;
    for (int fixed : { juce::KeyPress::spaceKey, juce::KeyPress::tabKey, juce::KeyPress::returnKey, juce::KeyPress::escapeKey, juce::KeyPress::deleteKey, juce::KeyPress::backspaceKey })
        if (c == fixed) return 0;
    if (c < 256) c = (int) juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) c);
    return c;
}

std::optional<Mapping> ControlMap::fromMidi (const juce::MidiMessage& m)
{
    if (! m.isNoteOn() && ! m.isController()) return {};
    Mapping r;
    r.midi = true;
    r.cc = m.isController();
    r.number = r.cc ? m.getControllerNumber() : m.getNoteNumber();
    r.channel = m.getChannel();
    return r;
}

bool ControlMap::isPress (Mapping& m, const juce::MidiMessage& msg, juce::uint32 now)
{
    if (! m.cc) return msg.isNoteOn();
    const int v = msg.getControllerValue(), before = m.last;
    const bool quick = m.lastMs != 0 && now - m.lastMs < 150; // a knob being turned, not a pedal pressed again
    m.last = v;
    m.lastMs = now;
    return v >= 64 && (before < 64 || ! quick);
}

std::optional<float> ControlMap::fader (Mapping& m, int value, float now, bool pickUp)
{
    const float pos = m.lo + (m.hi - m.lo) * (float) value / 127.0f;
    const float before = m.lastPos;
    m.lastPos = pos;
    if (pickUp)
    {
        const bool holding = m.setTo >= 0.0f && std::abs (now - m.setTo) < 0.012f; // nobody else moved it since
        const bool crossed = before >= 0.0f && (before - now) * (pos - now) <= 0.0f;
        if (! holding && ! crossed && std::abs (pos - now) > 0.03f) { m.setTo = -1.0f; return {}; }
    }
    m.setTo = pos;
    return pos;
}

// ---------------------------------------------------------------------------------------------

ControlSurface::ControlSurface() : list (juce::MidiDeviceListConnection::make ([this] { look(); })) {}
ControlSurface::~ControlSurface()
{
    list.reset();
    if (input != nullptr) input->stop();
    input.reset();
    cancelPendingUpdate();
}

void ControlSurface::choose (const juce::String& identifier, const juce::String& name)
{
    wantedId = identifier;
    wantedName = name;
    look();
}

void ControlSurface::look()
{
    juce::String found;
    if (wantedId.isNotEmpty())
    {
        const auto devices = juce::MidiInput::getAvailableDevices();
        for (const auto& d : devices) if (d.identifier == wantedId) found = d.identifier;
        if (found.isEmpty()) // another socket can change the identifier, not the name
            for (const auto& d : devices) if (d.name == wantedName) { found = d.identifier; break; }
    }
    if (found == openId && (input != nullptr || found.isEmpty())) return;
    if (input != nullptr) input->stop();
    input.reset();
    openId = found;
    if (found.isEmpty()) return;
    input = juce::MidiInput::openDevice (found, this);
    if (input != nullptr) input->start();
}

void ControlSurface::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    if (! m.isNoteOnOrOff() && ! m.isController()) return;
    {
        const juce::ScopedLock l (lock);
        if (waiting.size() < 512) waiting.push_back (m);
    }
    triggerAsyncUpdate();
}

void ControlSurface::handleAsyncUpdate()
{
    std::vector<juce::MidiMessage> now;
    {
        const juce::ScopedLock l (lock);
        now.swap (waiting);
    }
    if (onMessage)
        for (const auto& m : now) onMessage (m);
}
