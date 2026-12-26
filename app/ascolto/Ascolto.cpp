#include "Ascolto.h"
#include "GuideAnalyzer.h"
#include "Library.h"
#include "Resampler.h"

namespace ascolto
{
const char* engineName (int e) { return e == Apple ? "Apple" : e == Small ? "Whisper piccolo" : "Whisper medio"; }
juce::File modelFile (int e) { return e == Small ? GuideAnalyzer::defaultModelFile() : Library::appDataFolder().getChildFile ("ggml-small-q5_1.bin"); }
static juce::String modelUrl (int e) { return e == Small ? GuideAnalyzer::modelUrl() : juce::String ("https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-small-q5_1.bin"); }
juce::File folder() { return Library::appDataFolder().getChildFile ("Ascolto"); }
static juce::File settingsFile() { return folder().getChildFile ("impostazioni.json"); }

// ---------------------------------------------------------------------------------------------
// The microphone and the recognisers
// ---------------------------------------------------------------------------------------------

Listener::Listener() : juce::Thread ("ascolto")
{
    devices.initialise (0, 0, nullptr, false);
    startThread (juce::Thread::Priority::normal);
}

Listener::~Listener()
{
    devices.removeAudioCallback (this);
    devices.closeAudioDevice();
    stopThread (30000);
}

juce::StringArray Listener::microphones()
{
    auto* t = devices.getCurrentDeviceTypeObject();
    if (t == nullptr) return {};
    t->scanForDevices();
    return t->getDeviceNames (true);
}

juce::String Listener::open (const juce::String& device, int channel)
{
    devices.removeAudioCallback (this);
    devices.closeAudioDevice();
    const auto names = microphones();
    auto* t = devices.getCurrentDeviceTypeObject();
    if (t == nullptr || names.isEmpty()) return "Nessun microfono";
    juce::AudioDeviceManager::AudioDeviceSetup s;
    s.inputDeviceName = names.contains (device) ? device : names[juce::jlimit (0, names.size() - 1, t->getDefaultDeviceIndex (true))];
    s.useDefaultInputChannels = s.useDefaultOutputChannels = false;
    s.inputChannels.setBit (juce::jmax (0, channel));
    // the rate the card has now: Sequenze may be playing on the same one
    if (std::unique_ptr<juce::AudioIODevice> d (t->createDevice ({}, s.inputDeviceName)); d != nullptr)
    {
        s.sampleRate = d->getCurrentSampleRate();
        s.bufferSize = d->getCurrentBufferSizeSamples();
        if (channel >= d->getInputChannelNames().size()) { s.inputChannels.clear(); s.inputChannels.setBit (0); }
    }
    const auto problem = devices.setAudioDeviceSetup (s, true);
    if (problem.isEmpty()) devices.addAudioCallback (this);
    return problem;
}

juce::StringArray Listener::channels() const
{
    auto* d = devices.getCurrentAudioDevice();
    return d != nullptr ? d->getInputChannelNames() : juce::StringArray();
}

void Listener::set (const juce::String& n, std::array<bool, numEngines> wanted, bool saveTakes)
{
    {
        const juce::ScopedLock l (lock);
        name = n;
    }
    for (int e = 0; e < numEngines; ++e) on[(size_t) e] = wanted[(size_t) e];
    save = saveTakes;
}

juce::String Listener::engineState (int e) const
{
    if (e == Apple) return appleSpeech.problem();
    return ! modelFile (e).existsAsFile() ? juce::String ("scarica") : ready[(size_t) e].load() || ! on[(size_t) e].load() ? juce::String() : juce::String ("carico...");
}

void Listener::audioDeviceAboutToStart (juce::AudioIODevice* d)
{
    rate = d->getCurrentSampleRate();
    const int size = (int) (rate.load() * 20.0); // a slow answer must not lose what is said meanwhile
    ring.assign ((size_t) size, 0.0f);
    fifo.setTotalSize (size);
    fifo.reset();
}

void Listener::audioDeviceIOCallbackWithContext (const float* const* in, int numIn, float* const* out, int numOut, int n,
                                                 const juce::AudioIODeviceCallbackContext&)
{
    for (int c = 0; c < numOut; ++c)
        if (out[c] != nullptr) juce::FloatVectorOperations::clear (out[c], n);
    const float* x = nullptr;
    for (int c = 0; c < numIn && x == nullptr; ++c) x = in[c];
    if (x == nullptr) return;
    const auto r = juce::FloatVectorOperations::findMinAndMax (x, n);
    level = juce::jmax (level.load(), std::abs (r.getStart()), std::abs (r.getEnd()));
    int a, na, b, nb;
    fifo.prepareToWrite (n, a, na, b, nb);
    if (na > 0) juce::FloatVectorOperations::copy (ring.data() + a, x, na);
    if (nb > 0) juce::FloatVectorOperations::copy (ring.data() + b, x + na, nb);
    fifo.finishedWrite (na + nb);
}

void Listener::run()
{
    double now = 0.0;
    std::unique_ptr<pbc::SpeechSegmenter> cut;
    std::vector<float> x;
    while (! threadShouldExit())
    {
        for (int e = Small; e < numEngines; ++e)
            if (on[(size_t) e].load() && ! ready[(size_t) e].load() && modelFile (e).existsAsFile())
                ready[(size_t) e] = whisper[(size_t) e].load (modelFile (e).getFullPathName().toStdString());
        if (cut == nullptr || now != rate.load())
        {
            now = rate.load();
            cut = std::make_unique<pbc::SpeechSegmenter> (now);
        }
        const int n = juce::jmin (fifo.getNumReady(), (int) (now * 0.02));
        if (n < (int) (now * 0.02))
        {
            wait (20);
            continue;
        }
        x.resize ((size_t) n);
        int a, na, b, nb;
        fifo.prepareToRead (n, a, na, b, nb);
        std::copy (ring.begin() + a, ring.begin() + a + na, x.begin());
        std::copy (ring.begin() + b, ring.begin() + b + nb, x.begin() + na);
        fifo.finishedRead (na + nb);
        const bool ended = cut->process (x.data(), n);
        talking = cut->speaking();
        if (! ended) continue;

        const auto s = cut->sentence();
        pbc::SincResampler rs (now / 16000.0);
        std::vector<float> y ((size_t) ((double) s.size() / rs.ratio()));
        rs.process (s.data(), 0, (int64_t) s.size(), 0, (int) y.size(), y.data());
        busy = true;
        answer (std::move (y));
        busy = false;
    }
}

void Listener::answer (std::vector<float> y)
{
    float top = 0.0f;
    for (float v : y) top = juce::jmax (top, std::abs (v));
    if (top <= 0.0f) return;
    for (float& v : y) v *= 0.5f / top;

    juce::String n;
    {
        const juce::ScopedLock l (lock);
        n = name;
    }
    const auto when = juce::Time::getCurrentTime();
    juce::String csv, kind;
    for (int e = 0; e < numEngines; ++e)
    {
        if (! on[(size_t) e].load() || threadShouldExit()) continue;
        std::string heard;
        pbc::VoiceIntent i;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        if (e == Apple)
        {
            if (! appleSpeech.problem().empty()) continue;
            heard = appleSpeech.transcribe (y, { n.toStdString(), "ok " + n.toStdString(), "coro", "strofa", "bridge", "pre coro", "intro", "strumentale", "rifacciamo il coro", "riandiamo sul coro" });
            i = pbc::parseVoiceIntent (heard, n.toStdString());
        }
        else
        {
            if (! ready[(size_t) e].load()) continue;
            i = listenForCommand (whisper[(size_t) e], y, n.toStdString(), juce::jlimit (1, 4, juce::SystemStats::getNumCpus() / 2), heard);
        }
        Line line;
        line.time = when.formatted ("%H:%M:%S");
        line.engine = e;
        line.ms = (int) (juce::Time::getMillisecondCounterHiRes() - t0);
        line.heard = juce::String::fromUTF8 (heard.c_str()).trim().substring (0, 160);
        line.named = i.named;
        line.command = i.understood;
        line.result = juce::String (pbc::describe (i));
        if (! i.named) // what would happen if the name were not needed
            if (const auto free = pbc::parseWithoutName (heard); free.understood)
                line.result = juce::String (pbc::describe (free)) + " (senza nome)";
        if (line.command && i.risky) line.result << " (da confermare)";
        if (line.command && kind.isEmpty()) kind = line.result.retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -");
        csv << when.formatted ("%Y-%m-%d %H:%M:%S") << ";" << engineName (e) << ";" << (i.named ? "si" : "no") << ";" << line.result << ";"
            << line.heard.replaceCharacter (';', ',').replaceCharacters ("\r\n", "  ") << ";" << line.ms << "\n";
        juce::WeakReference<Listener> weak (this);
        juce::MessageManager::callAsync ([weak, line] { if (weak != nullptr && weak->onLine) weak->onLine (line); });
    }
    if (csv.isEmpty()) return;
    folder().createDirectory();
    const auto diary = folder().getChildFile ("elenco.csv");
    if (! diary.existsAsFile()) diary.appendText ("quando;motore;nome;comando;sentito;ms\n", false, false, "\n");
    diary.appendText (csv, false, false, "\n");
    if (! save.load()) return;
    const auto f = folder().getChildFile (when.formatted ("%Y-%m-%d %H.%M.%S ") + (kind.isEmpty() ? juce::String ("altro") : kind) + ".wav");
    f.deleteFile();
    if (auto stream = f.createOutputStream())
    {
        juce::WavAudioFormat wav;
        if (std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (stream.get(), 16000.0, 1, 16, {}, 0)); w != nullptr)
        {
            stream.release();
            const float* p = y.data();
            w->writeFromFloatArrays (&p, 1, (int) y.size());
        }
    }
}

// ---------------------------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------------------------

struct View::Download : public juce::URL::DownloadTaskListener
{
    Download (View& v, int e) : view (&v), engine (e), target (modelFile (e)), part (target.getSiblingFile (target.getFileName() + ".part"))
    {
        target.getParentDirectory().createDirectory();
        part.deleteFile();
        task = juce::URL (modelUrl (e)).downloadToFile (part, juce::URL::DownloadTaskOptions().withListener (this));
    }
    void finished (juce::URL::DownloadTask*, bool ok) override
    {
        juce::MessageManager::callAsync ([v = view, t = target, p = part, ok]
        {
            const bool good = ok && p.getSize() > 10 * 1024 * 1024 && p.moveFileTo (t);
            p.deleteFile();
            if (v == nullptr) return;
            v->loading.reset();
            v->problem = good ? juce::String() : "Download non riuscito";
            v->apply();
        });
    }
    void progress (juce::URL::DownloadTask*, juce::int64 done, juce::int64 total) override { if (total > 0) percent = (int) (done * 100 / total); }
    juce::Component::SafePointer<View> view;
    int engine;
    juce::File target, part;
    std::atomic<int> percent { 0 };
    std::unique_ptr<juce::URL::DownloadTask> task;
};

View::View()
{
    listener.onLine = [this] (Line l) { add (std::move (l)); };
    addAndMakeVisible (name);
    name.setIndents (10, 7);
    name.setFont (ui::font (15.0f, true));
    name.setText ("console", false);
    name.onTextChange = [this] { apply(); store(); };
    for (auto* c : { &mic, &channel }) addAndMakeVisible (*c);
    mic.onChange = [this] { openMic(); store(); };
    channel.onChange = [this] { openMic(); store(); };
    for (int e = 0; e < numEngines; ++e)
    {
        auto& b = engines[(size_t) e];
        b.setToggleable (true);
        b.setOn (e != Medium);
        b.onClick = [this, e]
        {
            if (e != Apple && engines[(size_t) e].isOn() && ! modelFile (e).existsAsFile()) download (e);
            if (e == Apple && engines[Apple].isOn()) listener.apple().askPermission ([] {});
            apply();
            store();
        };
        addAndMakeVisible (b);
    }
    takes.setText ("Apri le prove");
    takes.onClick = [] { folder().createDirectory(); folder().startAsProcess(); };
    clear.setText ("Svuota");
    clear.onClick = [this] { lines.clear(); sentences = 0; commands.fill (0); last.clear(); list.updateContent(); repaint(); };
    keep.setText ("Salva l'audio");
    keep.setToggleable (true);
    keep.setOnColour (ui::col::warn);
    keep.setTooltip ("Tiene ogni frase che sente, da chiunque sia detta");
    keep.onClick = [this] { apply(); };
    addAndMakeVisible (keep);
    addAndMakeVisible (takes);
    addAndMakeVisible (clear);
    list.setModel (this);
    list.setRowHeight (30);
    addAndMakeVisible (list);
    setSize (980, 660);

    load();
    juce::Component::SafePointer<View> safe (this);
    juce::RuntimePermissions::request (juce::RuntimePermissions::recordAudio, [safe] (bool)
    {
        juce::MessageManager::callAsync ([safe]
        {
            if (safe == nullptr) return;
            safe->openMic();
            if (safe->engines[Apple].isOn()) safe->listener.apple().askPermission ([] {}); // one question at a time
        });
    });
    startTimerHz (20);
}

View::~View() { stopTimer(); loading.reset(); list.setModel (nullptr); }

void View::load()
{
    const auto o = juce::JSON::parse (settingsFile());
    if (o.isObject())
    {
        name.setText (o["nome"].toString(), false);
        for (int e = 0; e < numEngines; ++e) engines[(size_t) e].setOn ((bool) o[juce::Identifier ("motore" + juce::String (e))]);
    }
    if (! AppleSpeech::compiledIn()) engines[Apple].setOn (false);
    const auto names = listener.microphones();
    for (int i = 0; i < names.size(); ++i) mic.addItem (names[i], i + 1);
    const int wanted = names.indexOf (o["microfono"].toString());
    if (wanted >= 0) mic.setSelectedId (wanted + 1, juce::dontSendNotification);
    channel.addItem ("1", 1 + juce::jmax (0, (int) o["ingresso"]));
    channel.setSelectedId (1 + juce::jmax (0, (int) o["ingresso"]), juce::dontSendNotification);
    apply();
}

void View::store()
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("nome", name.getText());
    o->setProperty ("microfono", mic.getText());
    o->setProperty ("ingresso", juce::jmax (0, channel.getSelectedId() - 1));
    for (int e = 0; e < numEngines; ++e) o->setProperty ("motore" + juce::String (e), engines[(size_t) e].isOn());
    folder().createDirectory();
    settingsFile().replaceWithText (juce::JSON::toString (juce::var (o)));
}

void View::apply()
{
    std::array<bool, numEngines> on;
    for (int e = 0; e < numEngines; ++e) on[(size_t) e] = engines[(size_t) e].isOn();
    listener.set (name.getText().trim().toLowerCase(), on, keep.isOn());
}

void View::openMic()
{
    problem = listener.open (mic.getText(), juce::jmax (0, channel.getSelectedId() - 1));
    const auto names = listener.microphones();
    mic.setSelectedId (names.indexOf (listener.deviceName()) + 1, juce::dontSendNotification);
    const auto ch = listener.channels();
    const int was = channel.getSelectedId();
    channel.clear (juce::dontSendNotification);
    for (int i = 0; i < ch.size(); ++i) channel.addItem (ch[i], i + 1);
    channel.setSelectedId (juce::jlimit (1, juce::jmax (1, ch.size()), was), juce::dontSendNotification);
}

void View::download (int e) { if (loading == nullptr) loading = std::make_unique<Download> (*this, e); }

void View::add (Line l)
{
    const bool newSentence = lines.empty() || lines.front().time != l.time || lines.front().engine >= l.engine;
    if (newSentence) ++sentences;
    if (l.command)
    {
        ++commands[(size_t) l.engine];
        last = l.result;
        lastMs = juce::Time::getMillisecondCounter();
    }
    lines.push_front (std::move (l));
    if (lines.size() > 500) lines.pop_back();
    list.updateContent();
    list.repaint();
    repaint();
}

void View::timerCallback()
{
    shownLevel = juce::jmax (listener.takeLevel(), shownLevel * 0.85f);
    for (int e = 0; e < numEngines; ++e)
    {
        auto state = listener.engineState (e);
        if (loading != nullptr && loading->engine == e) state = juce::String (loading->percent.load()) + "%";
        engines[(size_t) e].setText (juce::String (engineName (e)) + (state.isEmpty() ? juce::String() : " - " + state));
        engines[(size_t) e].setEnabled (e != Apple || AppleSpeech::compiledIn());
    }
    repaint (0, 0, getWidth(), 210);
}

void View::resized()
{
    auto r = getLocalBounds().reduced (20);
    r.removeFromTop (112);
    auto row = r.removeFromTop (34);
    row.removeFromLeft (52);
    name.setBounds (row.removeFromLeft (150));
    row.removeFromLeft (100);
    mic.setBounds (row.removeFromLeft (300));
    row.removeFromLeft (10);
    channel.setBounds (row.removeFromLeft (150));
    r.removeFromTop (12);
    row = r.removeFromTop (34);
    for (auto& b : engines) { b.setBounds (row.removeFromLeft (232)); row.removeFromLeft (8); }
    r.removeFromTop (14);
    row = r.removeFromBottom (34);
    clear.setBounds (row.removeFromRight (90));
    row.removeFromRight (8);
    takes.setBounds (row.removeFromRight (130));
    row.removeFromRight (8);
    keep.setBounds (row.removeFromRight (130));
    r.removeFromBottom (12);
    list.setBounds (r);
}

void View::paint (juce::Graphics& g)
{
    g.fillAll (ui::solid (ui::col::bg));
    const bool recent = last.isNotEmpty() && juce::Time::getMillisecondCounter() - lastMs < 5000;
    const auto big = juce::Rectangle<int> (20, 18, getWidth() - 40, 46);
    g.setFont (ui::font (34.0f, true));
    g.setColour (problem.isNotEmpty() ? ui::col::warn : recent || listener.speaking() ? ui::col::accent : ui::col::text);
    g.drawText (problem.isNotEmpty() ? problem : recent ? last : listener.speaking() ? "Ti sento" : listener.thinking() ? "..." : "In ascolto", big, juce::Justification::centredLeft, true);
    g.setFont (ui::font (13.0f));
    g.setColour (ui::col::textDim);
    g.drawText ("Solo prova: non tocca la musica", big, juce::Justification::centredRight, false);

    const auto bar = juce::Rectangle<float> (20.0f, 80.0f, (float) getWidth() - 40.0f, 8.0f);
    g.setColour (ui::solid (ui::col::raised));
    g.fillRoundedRectangle (bar, 4.0f);
    const float db = juce::Decibels::gainToDecibels (shownLevel, -60.0f);
    g.setColour (db > -3.0f ? ui::col::warn : ui::col::accent);
    g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f)), 4.0f);

    g.setColour (ui::col::textDim);
    g.setFont (ui::font (14.0f));
    g.drawText ("Nome", 20, name.getY(), 50, name.getHeight(), juce::Justification::centredLeft);
    g.drawText ("Microfono", name.getRight() + 20, name.getY(), 78, name.getHeight(), juce::Justification::centredLeft);
    juce::String count = "Frasi " + juce::String (sentences);
    for (int e = 0; e < numEngines; ++e)
        if (engines[(size_t) e].isOn()) count << "      " << engineName (e) << ": " << commands[(size_t) e] << " comandi";
    g.drawText (count, 20, takes.getY(), keep.getX() - 40, takes.getHeight(), juce::Justification::centredLeft, true);
}

void View::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool)
{
    if (row < 0 || row >= (int) lines.size()) return;
    const auto& l = lines[(size_t) row];
    g.setFont (ui::font (13.0f));
    g.setColour (ui::col::textFaint);
    g.drawText (l.time, 12, 0, 66, h, juce::Justification::centredLeft);
    g.drawText (engineName (l.engine), 80, 0, 104, h, juce::Justification::centredLeft);
    g.setFont (ui::font (14.0f, l.command));
    g.setColour (l.command ? ui::col::accent : l.named ? ui::col::warn : ui::col::textFaint);
    g.drawText (l.result, 188, 0, 230, h, juce::Justification::centredLeft, true);
    g.setFont (ui::font (13.0f));
    g.setColour (l.named ? ui::col::text : ui::col::textDim);
    g.drawText (l.heard, 424, 0, w - 424 - 70, h, juce::Justification::centredLeft, true);
    g.setColour (ui::col::textFaint);
    g.drawText (juce::String (l.ms / 1000.0, 1) + " s", w - 62, 0, 50, h, juce::Justification::centredRight);
}
} // namespace ascolto
