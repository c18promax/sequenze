#include "VoiceInput.h"
#include "Resampler.h"

VoiceInput::VoiceInput (juce::File model, juce::File recordings)
    : juce::Thread ("pbc-voice"), modelFile (std::move (model)), takes (std::move (recordings))
{
    for (const auto& d : juce::MidiInput::getAvailableDevices())
        if (auto in = juce::MidiInput::openDevice (d.identifier, this))
        {
            in->start();
            midi.push_back (std::move (in));
        }
    startThread (juce::Thread::Priority::normal);
}

VoiceInput::~VoiceInput()
{
    masterReference.clear();
    for (auto& m : midi) m->stop();
    midi.clear();
    devices.removeAudioCallback (this);
    devices.closeAudioDevice();
    signalThreadShouldExit();
    notify();
    stopThread (20000); // an answer being computed is finished first
}

juce::StringArray VoiceInput::microphones()
{
    juce::AudioDeviceManager m;
    m.initialise (0, 0, nullptr, false);
    if (auto* t = m.getCurrentDeviceTypeObject())
    {
        t->scanForDevices();
        return t->getDeviceNames (true);
    }
    return {};
}

juce::String VoiceInput::open (const juce::String& device, int channel, double wantedRate, int buffer)
{
    devices.removeAudioCallback (this);
    devices.closeAudioDevice();
    juce::AudioDeviceManager::AudioDeviceSetup s;
    if (devices.getCurrentDeviceTypeObject() == nullptr)
        devices.initialise (0, 0, nullptr, false);
    auto name = device;
    if (auto* t = devices.getCurrentDeviceTypeObject())
    {
        t->scanForDevices();
        const auto names = t->getDeviceNames (true);
        if (! names.contains (name)) name = names[juce::jmax (0, t->getDefaultDeviceIndex (true))];
    }
    if (name.isEmpty())
        return "Nessun microfono";
    s.inputDeviceName = name;
    s.outputDeviceName = {};
    s.useDefaultInputChannels = s.useDefaultOutputChannels = false;
    s.inputChannels.setBit (juce::jmax (0, channel));
    s.sampleRate = wantedRate;
    s.bufferSize = buffer;
    auto problem = devices.setAudioDeviceSetup (s, true);
    if (problem.isNotEmpty() && channel > 0) // another card, with fewer inputs
    {
        s.inputChannels.clear();
        s.inputChannels.setBit (0);
        problem = devices.setAudioDeviceSetup (s, true);
    }
    if (problem.isEmpty())
        devices.addAudioCallback (this);
    return problem;
}

juce::StringArray VoiceInput::channels() const
{
    auto* d = devices.getCurrentAudioDevice();
    return d != nullptr ? d->getInputChannelNames() : juce::StringArray();
}

bool VoiceInput::isOpen() const
{
    auto* d = devices.getCurrentAudioDevice();
    return d != nullptr && d->isPlaying();
}

void VoiceInput::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    rate = d->getCurrentSampleRate();
    ring.assign ((size_t) (rate.load() * (maxSeconds + 4.0)), 0.0f); // the thread reads the last seconds while more come in
    written = 0;
}

void VoiceInput::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                                   const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    const float* x = nullptr;
    for (int c = 0; c < numIn && x == nullptr; ++c) x = in[c];
    if (x == nullptr || ring.empty()) return;
    auto w = written.load();
    float top = 0.0f;
    for (int i = 0; i < n; ++i, ++w)
    {
        ring[(size_t) (w % (juce::int64) ring.size())] = x[i];
        top = juce::jmax (top, std::abs (x[i]));
    }
    written = w;
    if (top > level.load()) level = top;
}

void VoiceInput::press()
{
    if (holding.exchange (true)) return;
    from = juce::jmax ((juce::int64) 0, written.load() - (juce::int64) (0.25 * rate.load())); // people speak a hair before the pedal
}

void VoiceInput::release (std::vector<pbc::VoiceCommand> vocabulary)
{
    if (! holding.exchange (false) || ring.empty()) return;
    const auto to = written.load();
    const auto start = juce::jmax (from, to - (juce::int64) (maxSeconds * rate.load()));
    if ((double) (to - start) < 0.5 * rate.load()) return; // a tap, not a sentence
    {
        const juce::ScopedLock l (lock);
        job = std::make_unique<Job> (Job { start, to, std::move (vocabulary) });
        busy = true;
    }
    notify();
}

int VoiceInput::pedalCode (const juce::String& p)
{
    const int n = p.fromLastOccurrenceOf (" ", false, false).getIntValue();
    return p.startsWith ("cc ") ? juce::jlimit (0, 127, n) : p.startsWith ("nota ") ? 128 + juce::jlimit (0, 127, n) : -1;
}

void VoiceInput::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    const bool cc = m.isController(), note = m.isNoteOnOrOff();
    if (! cc && ! note) return;
    const int code = cc ? m.getControllerNumber() : 128 + m.getNoteNumber();
    const bool down = cc ? m.getControllerValue() >= 64 : m.isNoteOn();
    juce::WeakReference<VoiceInput> weak (this);
    if (learning.load() && down)
    {
        learning = false;
        pedal = code;
        const juce::String name = cc ? "cc " + juce::String (code) : "nota " + juce::String (code - 128);
        juce::MessageManager::callAsync ([weak, name] { if (weak != nullptr && weak->onPedalLearned) weak->onPedalLearned (name); });
        return;
    }
    if (code == pedal.load())
        juce::MessageManager::callAsync ([weak, down] { if (weak != nullptr && weak->onPedal) weak->onPedal (down); });
}

void VoiceInput::save (const std::vector<float>& x, double r, const juce::String& name)
{
    juce::File folder;
    {
        const juce::ScopedLock l (lock);
        folder = takes;
    }
    if (folder == juce::File() || ! folder.createDirectory()) return;
    const auto f = folder.getNonexistentChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H.%M.%S ") + name, ".wav", false);
    juce::WavAudioFormat wav;
    auto stream = f.createOutputStream();
    if (stream == nullptr) return;
    if (std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream.get(), r, 1, 16, {}, 0)); w != nullptr)
    {
        stream.release();
        const float* p = x.data();
        w->writeFromFloatArrays (&p, 1, (int) x.size());
    }
}

void VoiceInput::run()
{
    VoiceRecognizer rec;
    while (! threadShouldExit())
    {
        if (! rec.loaded() && modelFile.existsAsFile())
            ready = rec.load (modelFile.getFullPathName().toStdString());
        std::unique_ptr<Job> now;
        {
            const juce::ScopedLock l (lock);
            now = std::move (job);
        }
        if (now == nullptr)
        {
            busy = false;
            wait (rec.loaded() ? -1 : 2000); // no model yet: it may be on its way
            continue;
        }
        const double r = rate.load();
        std::vector<float> x ((size_t) (now->to - now->from));
        for (size_t i = 0; i < x.size(); ++i) x[i] = ring[(size_t) ((now->from + (juce::int64) i) % (juce::int64) ring.size())];
        float top = 0.0f;
        for (float v : x) top = juce::jmax (top, std::abs (v));

        Answer a;
        if (top > 0.003f && rec.loaded()) // -50 dB: a closed microphone
        {
            pbc::SincResampler rs (r / 16000.0);
            std::vector<float> y ((size_t) ((double) x.size() / rs.ratio()));
            rs.process (x.data(), 0, (int64_t) x.size(), 0, (int) y.size(), y.data());
            const float gain = 0.5f / top; // a far voice as loud as a near one
            for (float& v : y) v *= gain;
            a = rec.recognise (y, now->vocabulary, juce::jlimit (1, 4, juce::SystemStats::getNumCpus() / 2));
        }
        save (x, r, a.command >= 0 ? juce::String (now->vocabulary[(size_t) a.command].phrases[0]).replaceCharacter ('\'', ' ') : juce::String ("non capito"));
        busy = false;
        juce::WeakReference<VoiceInput> weak (this);
        juce::MessageManager::callAsync ([weak, a] { if (weak != nullptr && weak->onAnswer) weak->onAnswer (a); });
    }
}
