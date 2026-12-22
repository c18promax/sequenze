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
        if (argc > 3) // pictures only: every screen in every skin
        {
            auto show = [&] (juce::Component& c, const juce::String& name) { pump (250); shot (c, pics.getChildFile (name + ".png")); };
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
       #if JUCE_MAC
        if (pics.isDirectory()) // what is really on the screen
            juce::ignoreUnused (std::system (("screencapture -x '" + pics.getChildFile ("screen.png").getFullPathName() + "'").toRawUTF8()));
       #endif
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
