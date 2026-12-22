// Measures what the whole app costs: CPU (whole process, interface, audio) and the longest stall of the
// interface, with a pretend 20-output card running in real time. Not part of the app.
//   ui_bench <folder with the stems> [png folder]
#include <juce_audio_utils/juce_audio_utils.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>
#define private public
#include "MainComponent.cpp"
#undef private
#include <sys/resource.h>
#include <time.h>

// with gperftools preloaded (LD_PRELOAD=libprofiler.so.0 PROF=folder) every measure also writes a profile
extern "C" int ProfilerStart (const char*) __attribute__ ((weak));
extern "C" void ProfilerStop() __attribute__ ((weak));

namespace
{
double threadCpuMs()
{
    timespec t {};
    clock_gettime (CLOCK_THREAD_CPUTIME_ID, &t);
    return (double) t.tv_sec * 1000.0 + (double) t.tv_nsec * 1.0e-6;
}

// a card with 20 outputs that calls the app back in real time
class BenchDevice : public juce::AudioIODevice, private juce::Thread
{
public:
    BenchDevice() : juce::AudioIODevice ("Bench", "Bench"), juce::Thread ("bench-audio") {}
    ~BenchDevice() override { close(); }
    juce::StringArray getOutputChannelNames() override { juce::StringArray a; for (int i = 1; i <= 20; ++i) a.add (juce::String (i)); return a; }
    juce::StringArray getInputChannelNames() override { return {}; }
    juce::Array<double> getAvailableSampleRates() override { return { 48000.0 }; }
    juce::Array<int> getAvailableBufferSizes() override { return { 512 }; }
    int getDefaultBufferSize() override { return 512; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { opened = true; return {}; }
    void close() override { stop(); opened = false; }
    bool isOpen() override { return opened; }
    void start (juce::AudioIODeviceCallback* c) override { cb = c; c->audioDeviceAboutToStart (this); startThread (juce::Thread::Priority::highest); }
    void stop() override { stopThread (2000); if (cb != nullptr) { cb->audioDeviceStopped(); cb = nullptr; } }
    bool isPlaying() override { return isThreadRunning(); }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return 512; }
    double getCurrentSampleRate() override { return 48000.0; }
    int getCurrentBitDepth() override { return 24; }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setRange (0, 20, true); return b; }
    juce::BigInteger getActiveInputChannels() const override { return {}; }
    int getOutputLatencyInSamples() override { return 512; }
    int getInputLatencyInSamples() override { return 0; }

    static inline std::atomic<double> worstBlockMs { 0.0 }, audioCpuMs { 0.0 };

private:
    void run() override
    {
        juce::AudioBuffer<float> out (20, 512);
        double next = juce::Time::getMillisecondCounterHiRes();
        while (! threadShouldExit())
        {
            const double t0 = threadCpuMs();
            cb->audioDeviceIOCallbackWithContext (nullptr, 0, out.getArrayOfWritePointers(), 20, 512, {});
            const double ms = threadCpuMs() - t0;
            if (ms > worstBlockMs.load()) worstBlockMs = ms;
            audioCpuMs = audioCpuMs.load() + ms;
            next += 512.0 * 1000.0 / 48000.0;
            const double wait = next - juce::Time::getMillisecondCounterHiRes();
            if (wait > 0.0) std::this_thread::sleep_for (std::chrono::microseconds ((int) (wait * 1000.0)));
            else if (wait < -200.0) next = juce::Time::getMillisecondCounterHiRes();
        }
    }
    bool opened = false;
    juce::AudioIODeviceCallback* cb = nullptr;
};

class BenchType : public juce::AudioIODeviceType
{
public:
    BenchType() : juce::AudioIODeviceType ("Bench") {}
    void scanForDevices() override {}
    juce::StringArray getDeviceNames (bool) const override { return { "Bench" }; }
    int getDefaultDeviceIndex (bool) const override { return 0; }
    int getIndexOfDevice (juce::AudioIODevice* d, bool) const override { return d != nullptr ? 0 : -1; }
    bool hasSeparateInputsAndOutputs() const override { return false; }
    juce::AudioIODevice* createDevice (const juce::String&, const juce::String&) override { return new BenchDevice(); }
};

// CPU ms of the interface thread (this one) and of the whole process
struct Cpu { double ui = 0.0, total = 0.0; };
Cpu cpuNow()
{
    rusage u {};
    getrusage (RUSAGE_SELF, &u);
    auto ms = [] (const timeval& t) { return (double) t.tv_sec * 1000.0 + (double) t.tv_usec / 1000.0; };
    return { threadCpuMs(), ms (u.ru_utime) + ms (u.ru_stime) };
}

struct StallWatch : private juce::Timer // the longest time the interface was busy
{
    StallWatch() { last = juce::Time::getMillisecondCounterHiRes(); startTimer (5); }
    void timerCallback() override
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        worst = juce::jmax (worst, now - last);
        last = now;
    }
    double take() { const double w = worst; worst = 0.0; last = juce::Time::getMillisecondCounterHiRes(); return w; }
    double last = 0.0, worst = 0.0;
};

void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

void measure (const char* what, int ms, StallWatch& w)
{
    BenchDevice::worstBlockMs = 0.0;
    w.take();
    const auto a = cpuNow();
    const double audio0 = BenchDevice::audioCpuMs.load();
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    const char* prof = getenv ("PROF");
    if (prof != nullptr && ProfilerStart != nullptr)
        ProfilerStart ((juce::String (prof) + "/" + juce::String (what).retainCharacters ("abcdefghijklmnopqrstuvwxyz") + ".prof").toRawUTF8());
    pump (ms);
    if (prof != nullptr && ProfilerStop != nullptr) ProfilerStop();
    const double sec = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
    const auto b = cpuNow();
    const double audio = BenchDevice::audioCpuMs.load() - audio0;
    std::printf ("%-28s total %5.1f%%  interface %5.1f%%  audio %5.2f%%  | worst audio block %.2f ms, worst stall %.0f ms\n", what,
                 (b.total - a.total) / sec / 10.0, (b.ui - a.ui) / sec / 10.0, audio / sec / 10.0, BenchDevice::worstBlockMs.load(), w.take());
    std::fflush (stdout);
}

void screen ([[maybe_unused]] const juce::File& f) // Mac: what is really on the screen
{
   #if JUCE_MAC
    juce::ignoreUnused (std::system (("screencapture -x '" + f.getFullPathName() + "'").toRawUTF8()));
   #endif
}

void shot (juce::Component& c, const juce::File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f);
    f.deleteFile();
    juce::FileOutputStream o (f);
    juce::PNGImageFormat().writeImageToStream (img, o);
}

} // namespace

int main (int argc, char** argv)
{
    const juce::File stems (argc > 1 ? argv[1] : ".");
    const juce::File pics (argc > 2 ? argv[2] : "");
    juce::ScopedJuceInitialiser_GUI init;
   #if JUCE_LINUX
    juce::Desktop::getInstance().setGlobalScaleFactor (2.0f); // like a Retina screen
   #endif
    ui::LookAndFeel lf;
    juce::LookAndFeel::setDefaultLookAndFeel (&lf);
    {
        juce::DocumentWindow win ("Sequenze", juce::Colours::black, 0);
        auto* mc = new MainComponent();
        win.setContentOwned (mc, true);
        win.setTopLeftPosition (0, 0);
        win.setVisible (true);
        juce::Process::makeForegroundProcess();
        if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            std::printf ("screen %s, scale %.1f\n", d->totalArea.toString().toRawUTF8(), d->scale);
        mc->deviceManager.addAudioDeviceType (std::make_unique<BenchType>());
        mc->deviceManager.setCurrentAudioDeviceType ("Bench", true);
        StallWatch w;
        pump (1500);
        measure ("empty app", 5000, w);

       #if __has_include("SettingsView.h")
        if (argc > 3 && juce::String (argv[3]) == "check") // the app used as a person would
        {
            int bad = 0;
            auto check = [&bad] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += ok ? 0 : 1; };
            auto waitFor = [] (std::function<bool()> f, int ms) { for (int t = 0; t < ms && ! f(); t += 20) pump (20); return f(); };
            auto modal = [] { return juce::Component::getCurrentlyModalComponent(); };

            check (mc->welcome != nullptr && mc->welcome->isVisible() && ! mc->mixer.isVisible(), "nothing loaded: the welcome page");
            // a folder dropped on the window
            const auto work = pics.getChildFile ("Canzone di prova");
            work.createDirectory();
            for (const auto& f : stems.findChildFiles (juce::File::findFiles, false, "0[1-5]*.wav")) f.copyFileTo (work.getChildFile (f.getFileName()));
            check (mc->isInterestedInFileDrag ({ work.getFullPathName() }), "a folder can be dropped");
            check (! mc->isInterestedInFileDrag ({ "/tmp/x.txt" }), "a text file cannot");
            mc->filesDropped ({ work.getFullPathName() }, 10, 10);
            check (waitFor ([&] { return modal() != nullptr; }, 2000), "it asks title and key");
            if (auto* w = dynamic_cast<juce::AlertWindow*> (modal()))
            {
                check (w->getTextEditorContents ("title") == "Canzone di prova", "the title is the folder's name");
                w->exitModalState (1);
            }
            check (waitFor ([&] { return mc->engine.numStems() == 5; }, 4000), "the song is loaded with its 5 tracks");
            waitFor ([&] { return ! mc->isAnalysing() && ! mc->peakBuilder->isThreadRunning(); }, 60000);
            pump (300);
            check (mc->welcome == nullptr && mc->mixer.isVisible() && mc->timeline.isVisible(), "the welcome page is gone");
            const auto first = mc->currentSong();

            // the song's window: opened and closed, nothing changes; a new title, only the title
            const auto before = Library::songToJson (mc->engine.getSong());
            showSongWindow (*mc);
            pump (400);
            if (modal() != nullptr) modal()->exitModalState (0);
            pump (400);
            check (Library::songToJson (mc->engine.getSong()) == before, "the song's window changes nothing by itself");

            // mixer: mute and level survive a song change
            mc->engine.setStemMute (3, true);
            mc->engine.setStemGainDb (2, -7.0f);
            mc->loadEmptySong ("Vuota", 90.0);
            pump (300);
            check (mc->engine.getSong().isEmpty(), "an empty song");
            mc->loadSongById (first);
            pump (300);
            check (mc->engine.isStemMuted (3) && std::abs (mc->engine.stemGainDb (2) + 7.0f) < 0.01f, "mute and level are still there");

            // idle: slow timer; play: fast again
            check (waitFor ([&] { return mc->slowTimer; }, 6000), "stopped: the app rests");
            mc->togglePlay();
            check (! mc->slowTimer && mc->engine.isPlaying(), "play: awake at once");
            pump (500);
            mc->engine.requestBlockJump (2);
            check (waitFor ([&] { return mc->engine.currentBlock() == 2; }, 9000), "a jump arrives");
            mc->togglePlay();

            // a track that is not there any more
            mc->loadEmptySong ("Vuota 2", 90.0);
            pump (200);
            work.getChildFile ("04 Perc.wav").moveFileTo (pics.getChildFile ("altrove.wav"));
            mc->loadSongById (first);
            pump (300);
            check (mc->engine.numStems() == 5 && mc->engine.isStemMissing (3), "one file missing: the others play");
            check (modal() != nullptr, "and it offers to look for it");
            if (modal() != nullptr) modal()->exitModalState (0);
            pump (200);
            mc->togglePlay();
            pump (600);
            check (mc->engine.isPlaying() && mc->engine.positionSeconds() > 0.2, "it plays");
            mc->togglePlay();

            // removing and moving tracks, undo
            mc->askRemoveTrack (4);
            pump (200);
            if (modal() != nullptr) modal()->exitModalState (1);
            check (waitFor ([&] { return mc->engine.numStems() == 4; }, 2000), "a track removed");
            pump (1200);
            mc->undo();
            check (waitFor ([&] { return mc->engine.numStems() == 5; }, 2000), "undo brings it back");

            // the outputs of click, pad and the master level are kept
            mc->mixer.onClickChannel (4);
            mc->mixer.onPadOutput (2);
            mc->mixer.onMasterLevel (-3.0f);
            mc->saveAppSettings();
            const auto saved = mc->library.loadSettings();
            check ((int) saved["clickChannel"] == 4 && (int) saved["padPair"] == 2 && std::abs ((double) saved["masterDb"] + 3.0) < 0.01, "outputs and master level saved");
            // every page of the settings opens in every skin
            for (int k = 0; k < ui::skinCount; ++k)
            {
                mc->setSkin (k);
                for (int p = 0; p < 6; ++p)
                {
                    showSettingsWindow (*mc, (SettingsPage) p);
                    pump (300);
                    if (modal() != nullptr) modal()->exitModalState (0);
                    pump (200);
                }
            }
            check (true, "settings opened and closed in every skin");
            std::printf (bad == 0 ? "All checks passed.\n" : "%d check(s) failed.\n", bad);
            return bad == 0 ? 0 : 1;
        }
        if (argc > 3) // pictures only: every screen in every skin
        {
            auto show = [&] (juce::Component& c, const juce::String& name) { pump (250); shot (c, pics.getChildFile (name + ".png")); if (! name.contains ("-") || name.endsWith ("imp1")) screen (pics.getChildFile (name + "-screen.png")); };
            show (*mc, "welcome");
            auto fs = stems.findChildFiles (juce::File::findFiles, false, "*.wav");
            fs.sort();
            mc->loadSongFromFiles (fs, "Prova", 120.0, 0.0, "D");
            while (mc->isAnalysing() || mc->peakBuilder->isThreadRunning()) pump (50);
            mc->togglePlay();
            pump (6000);
            for (int k = 0; k < ui::skinCount; ++k)
            {
                mc->setSkin (k);
                mc->engine.requestBlockJump (3);
                show (*mc, "skin" + juce::String (k));
                for (int p = 0; p < 6; ++p)
                {
                    showSettingsWindow (*mc, (SettingsPage) p);
                    pump (250);
                    if (auto* top = juce::Component::getCurrentlyModalComponent()) { show (*top, "skin" + juce::String (k) + "-imp" + juce::String (p)); top->exitModalState (0); }
                }
                showSongWindow (*mc);
                pump (250);
                if (auto* top = juce::Component::getCurrentlyModalComponent()) { show (*top, "skin" + juce::String (k) + "-canzone"); top->exitModalState (0); }
            }
            mc->setSkin (0);
            mc->showMenu();
            pump (300);
            screen (pics.getChildFile ("menu-screen.png"));
            for (int i = 0; i < juce::Desktop::getInstance().getNumComponents(); ++i)
                if (auto* c = juce::Desktop::getInstance().getComponent (i); c != &win) shot (*c, pics.getChildFile ("menu.png"));
            juce::PopupMenu::dismissAllActiveMenus();
            mc->togglePlay();
            pump (300);
            return 0;
        }
       #endif

        auto files = stems.findChildFiles (juce::File::findFiles, false, "*.wav");
        files.sort();
        w.take();
        double cpu0 = cpuNow().total;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        const auto id = mc->loadSongFromFiles (files, "Prova", 120.0, 0.0, "D");
        while (mc->isAnalysing() || (mc->peakBuilder != nullptr && mc->peakBuilder->isThreadRunning())) pump (50);
        double cpu1 = cpuNow().total;
        std::printf ("%-34s %.0f ms of CPU, %.1f s, worst stall %.0f ms\n", "first import (with analysis)", cpu1 - cpu0,
                     (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0, w.take());

        // a second song, then back to the first: what a song change costs
        mc->loadEmptySong ("Vuota", 100.0);
        pump (1500);
        w.take();
        cpu0 = cpuNow().total;
        mc->loadSongById (id);
        for (int i = 0; i < 20 || (mc->peakBuilder != nullptr && mc->peakBuilder->isThreadRunning()); ++i) pump (50);
        cpu1 = cpuNow().total;
        std::printf ("%-34s %.0f ms of CPU, worst stall %.0f ms\n", "opening it again", cpu1 - cpu0, w.take());

        pump (1000);
        measure ("song open, stopped", 8000, w);
        mc->togglePlay();
        pump (500);
        measure ("playing, timeline open", 15000, w);
        if (pics.isDirectory()) shot (*mc, pics.getChildFile ("open.png"));
        if (pics.isDirectory()) screen (pics.getChildFile ("screen.png"));
        mc->setTimelineHidden (true);
        pump (300);
        measure ("playing, timeline folded", 15000, w);
        if (pics.isDirectory()) shot (*mc, pics.getChildFile ("folded.png"));
        mc->setTimelineHidden (false);
        if (ui::skinCount > 2) { mc->setSkin (2); pump (300); measure ("playing, glass skin", 10000, w); mc->setSkin (0); }
        mc->togglePlay();
        pump (300);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    return 0;
}
