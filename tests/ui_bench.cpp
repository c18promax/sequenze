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
#include "MenuBar.h"
#include "MainComponent.cpp"
#undef private
#include <dlfcn.h>
#include <sys/resource.h>
#include <unistd.h>
#include <time.h>

// with gperftools preloaded (LD_PRELOAD=libprofiler.so.0 PROF=folder) every measure also writes a profile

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
    static inline std::atomic<int> watch { 0 }, gaps { 0 }; // outputs 3..watch: a block of nothing is a gap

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
            for (int ch = 2; ch < watch.load(); ++ch)
                if (juce::approximatelyEqual (out.getMagnitude (ch, 0, 512), 0.0f)) ++gaps;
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
    const char* prof = getenv ("PROF"); // with libprofiler.so preloaded
    const auto profilerStart = (int (*) (const char*)) dlsym (RTLD_DEFAULT, "ProfilerStart");
    const auto profilerStop = (void (*)()) dlsym (RTLD_DEFAULT, "ProfilerStop");
    if (prof != nullptr && profilerStart != nullptr)
        profilerStart ((juce::String (prof) + "/" + juce::String (what).retainCharacters ("abcdefghijklmnopqrstuvwxyz") + ".prof").toRawUTF8());
   #if JUCE_MAC
    if (const char* folder = getenv ("SAMPLE")) // where the time goes, by the system's own profiler
        juce::ignoreUnused (std::system (("sample " + juce::String ((int) getpid()) + " 4 -file '" + folder + "/" + juce::String (what).replaceCharacter (' ', '-') + ".txt' >/dev/null 2>&1 &").toRawUTF8()));
   #endif
    pump (ms);
    if (prof != nullptr && profilerStop != nullptr) profilerStop();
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

// Songs on a (pretend) spinning disk: how long the window is stuck, how soon it plays, what goes missing
void diskTrial (MainComponent& mc, const juce::File& root, StallWatch& w)
{
    auto drop = (void (*)()) dlsym (RTLD_DEFAULT, "hdd_drop");
    auto stats = (void (*) (double*, long*, long*, double*, long*)) dlsym (RTLD_DEFAULT, "hdd_stats");
    auto report = [&] (const char* what, double extra)
    {
        double ui = 0, mb = 0; long calls = 0, seeks = 0, opens = 0;
        if (stats != nullptr) stats (&ui, &calls, &seeks, &mb, &opens);
        else
        {
            static juce::int64 bytes0 = 0;
            static int pieces0 = 0;
            mb = (double) (disk::BulkInput::total.load() - bytes0) / 1.0e6;
            seeks = disk::BulkInput::pieces.load() - pieces0;
            bytes0 = disk::BulkInput::total.load();
            pieces0 = disk::BulkInput::pieces.load();
        }
        std::printf ("   %-34s %7.0f ms | finestra ferma al massimo %5.0f ms | la finestra ha aspettato il disco %5.0f ms | salti %5ld, letti %5.0f MB, aperture %ld\n", what, extra, w.take(), ui, seeks, mb, opens);
        std::fflush (stdout);
    };
    auto dirs = root.findChildFiles (juce::File::findDirectories, false);
    dirs.sort();
    mc.engine.setLeveller (false, -18.0f, -1.0f);
    juce::StringArray ids;
    for (const auto& d : dirs)
    {
        auto files = d.findChildFiles (juce::File::findFiles, false, "*.wav;*.mp3;*.m4a");
        files.sort();
        auto song = mc.songFromFiles (files, d.getFileName(), 120.0, 0.0, "C", pbc::TimeSignature { 4, 4 }, {}, {}, {});
        song.analysed = true;
        song.sections.clear();
        for (int k = 0; k < 30; ++k)
        {
            pbc::Section sc; sc.startBar = k * 4; sc.lengthBars = 4;
            song.sections.push_back (sc);
            pbc::setSectionPart (song, k, k % 3 == 0 ? pbc::Strofa : k % 3 == 1 ? pbc::Ritornello : pbc::Bridge);
        }
        song.syncArrangements();
        song.newArrangementFromCurrent ("prova"); // 26 blocks, none after its neighbour
        auto& bl = song.arrangements.back().blocks;
        const auto copy = bl;
        bl.clear();
        for (int k = 0; k < 26; ++k) bl.push_back (copy[(size_t) ((k * 7) % 30)]);
        song.activeArrangement = 0;
        ids.add (mc.addToLibrary (song));
    }
    for (int pass = 0; pass < 2; ++pass) // the first time (waves to make), then again with a cold disk
        for (int s = 0; s < ids.size(); ++s)
        {
            if (drop != nullptr) drop();
            pump (300);
            w.take();
            std::printf ("%s, %s\n", dirs[s].getFileName().toRawUTF8(), pass == 0 ? "prima volta" : "disco freddo");
            double t0 = juce::Time::getMillisecondCounterHiRes();
            mc.loadSongById (ids[s]);
            while (mc.currentSongId != ids[s] && juce::Time::getMillisecondCounterHiRes() - t0 < 60000.0) pump (5);
            const double chosen = juce::Time::getMillisecondCounterHiRes() - t0;
            pump (20);
            report ("scelta della canzone", chosen);
            t0 = juce::Time::getMillisecondCounterHiRes();
            const auto from = mc.engine.positionNow();
            mc.togglePlay();
            while (mc.engine.positionNow() <= from && juce::Time::getMillisecondCounterHiRes() - t0 < 60000.0) pump (5);
            const double sound = juce::Time::getMillisecondCounterHiRes() - t0;
            pump (20);
            report ("da Play al suono", sound);
            BenchDevice::gaps = 0;
            BenchDevice::watch = juce::jmin (16, mc.engine.numStems());
            pump (6000);
            const int early = BenchDevice::gaps.load();
            report ("suona 6 s", 0);
            double worst = 0.0; // parts chosen by hand: when does the jump happen, against the next bar line
            for (int j = 0; j < 4; ++j)
            {
                const int target = (mc.engine.currentBlock() + 5 + j) % 26;
                const double bar = mc.engine.getSong().tempo.secondsToBar (mc.engine.positionSeconds());
                const double wait = (std::ceil (bar + 1.0e-6) - bar) * 2000.0;
                const double r0 = juce::Time::getMillisecondCounterHiRes();
                mc.engine.requestBlockJump (target);
                while ((mc.engine.currentBlock() != target || mc.engine.pendingJumpBlock() >= 0) && juce::Time::getMillisecondCounterHiRes() - r0 < 8000.0) pump (5);
                worst = juce::jmax (worst, juce::Time::getMillisecondCounterHiRes() - r0 - wait);
                pump (700);
            }
            report ("salti: ritardo oltre la battuta", worst);
            pump (4000);
            BenchDevice::watch = 0;
            std::printf ("   buchi nell'audio: %d nei primi 6 s, %d in tutto (blocchi vuoti x traccia)\n", early, BenchDevice::gaps.load());
            mc.engine.stop();
            pump (100);
            w.take();
            t0 = juce::Time::getMillisecondCounterHiRes();
            for (int t = 0; t < 2400 && mc.peakBuilder != nullptr && mc.peakBuilder->isThreadRunning(); ++t) pump (25);
            report ("onde pronte dopo lo stop", juce::Time::getMillisecondCounterHiRes() - t0);
        }

    // hands in a hurry: three songs touched one after the other, Play at once
    if (ids.size() < 3) return;
    for (int round = 0; round < 3; ++round)
    {
        if (drop != nullptr) drop();
        w.take();
        for (int k = 0; k < 3; ++k) { mc.loadSongById (ids[(round + k) % 3]); pump (30); }
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        const auto last = ids[(round + 2) % 3];
        mc.togglePlay();
        while (! (mc.currentSongId == last && mc.engine.isPlaying()) && juce::Time::getMillisecondCounterHiRes() - t0 < 30000.0) pump (5);
        std::printf ("raffica %d: %s, suona dopo %.0f ms, finestra ferma al massimo %.0f ms\n", round, mc.currentSongId == last && mc.engine.isPlaying() ? "giusta" : "SBAGLIATA",
                     juce::Time::getMillisecondCounterHiRes() - t0, w.take());
        pump (500);
        mc.engine.stop();
        pump (300);
    }

    // from one song to the next without stopping, both on the slow disk
    const auto set = mc.library.addSetlist ("Prova");
    mc.setlistPanel.setlistId = set;
    if (auto* sl = mc.library.findSetlist (set))
        for (const auto& id : ids)
        {
            sl->songIds.add (id);
            sl->transitions[id].mode = id == ids[0] ? TransitionMode::Overlap : id == ids[1] ? TransitionMode::AutoLink : TransitionMode::CueNext;
        }
    mc.setlistPanel.refresh();
    if (drop != nullptr) drop();
    mc.loadSongById (ids[0]);
    for (int t = 0; t < 2000 && mc.currentSongId != ids[0]; ++t) pump (10);
    for (int k = 0; k + 1 < ids.size() && k < 2; ++k)
    {
        if (mc.engine.isPlaying()) mc.engine.stop();
        pump (100);
        const auto& bl = mc.engine.playBlocks();
        mc.engine.locateBlock ((int) bl.size() - 1 - (k == 0 ? 1 : 0));
        mc.engine.locate (bl[bl.size() - 1 - (k == 0 ? 1 : 0)].end - 48000 * 5);
        if (drop != nullptr) drop();
        mc.togglePlay();
        for (int t = 0; t < 2000 && ! mc.engine.isPlaying(); ++t) pump (10);
        pump (1500);
        w.take();
        const int missed0 = disk::DiskStream::missed.load();
        BenchDevice::gaps = 0;
        BenchDevice::watch = 16;
        int silent = 0;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        while (juce::Time::getMillisecondCounterHiRes() - t0 < 25000.0 && ! (mc.currentSongId == ids[k + 1] && mc.engine.isPlaying() && ! mc.deckAudible()))
        {
            pump (10);
            if (! mc.engine.isPlaying() && ! mc.deckAudible()) ++silent;
        }
        const double took = juce::Time::getMillisecondCounterHiRes() - t0;
        pump (3000);
        BenchDevice::watch = 0;
        std::printf ("passaggio %d: %s in %.1f s, silenzi %d, blocchi vuoti %d, letture in ritardo %d, finestra ferma al massimo %.0f ms\n", k + 1,
                     mc.currentSongId == ids[k + 1] && mc.engine.isPlaying() ? "riuscito" : "FALLITO", took / 1000.0, silent, BenchDevice::gaps.load(),
                     disk::DiskStream::missed.load() - missed0, w.take());
    }
    mc.engine.stop();
    pump (200);
}

} // namespace

#if PBC_FREE_PITCH
// The code, then a setlist up to the cloud and down again on a computer that has nothing
static int cloudTrial (MainComponent& mc, const juce::File& stems, const juce::File& pics, const juce::MemoryBlock& secret)
{
    int bad = 0;
    auto check = [&bad] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += ok ? 0 : 1; };
    auto waitFor = [] (std::function<bool()> f, int ms) { for (int t = 0; t < ms && ! f(); t += 20) pump (20); return f(); };
    auto modal = [] { return dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent()); };
    auto shot = [&] (juce::Component& c, const char* name)
    {
        const auto out = pics.getChildFile (juce::String (name) + ".png"); out.deleteFile();
        juce::FileOutputStream o (out); juce::PNGImageFormat().writeImageToStream (c.createComponentSnapshot (c.getLocalBounds(), true, 2.0f), o);
    };
    pics.createDirectory();
    check (waitFor ([&] { return modal() != nullptr; }, 3000), "the first time it asks for the code");
    if (auto* w = modal()) { shot (*w, "codice"); w->exitModalState (0); }
    pump (300);
    check (mc.codeNeeded() && ! mc.pass.canPlay() && mc.shelf == nullptr, "no code yet");

    auto files = stems.findChildFiles (juce::File::findFiles, false, "0[1-4]*.wav"); files.sort();
    const auto folder = pics.getChildFile ("Mio brano"); folder.createDirectory();
    for (auto& x : files) { x.copyFileTo (folder.getChildFile (x.getFileName())); x = folder.getChildFile (x.getFileName()); }
    { auto s = mc.songFromFiles (files, "Gloria a Te", 74.0, 0.5, "D", pbc::TimeSignature { 4, 4 }, {}, {}, {}); const auto i = mc.addToLibrary (s); mc.loadSongById (i); mc.startAnalysis (i); }
    check (waitFor ([&] { return mc.engine.numStems() == 4; }, 8000), "a song can be opened without a code");
    waitFor ([&] { return ! mc.isAnalysing(); }, 60000);
    mc.togglePlay(); pump (400);
    check (! mc.engine.isPlaying() && ! mc.engine.isStarting() && modal() != nullptr, "but not played: it asks for the code");
    if (auto* w = modal()) { w->getTextEditor ("codice")->setText ("SEQ1.sbagliato"); w->exitModalState (1); }
    check (waitFor ([&] { return modal() != nullptr; }, 2000) && ! mc.pass.canPlay(), "a wrong one: again");
    permit::Code c; c.id = "p1"; c.name = "Anna"; c.days = 92; c.startBy = permit::today() + 30; c.lastDay = c.startBy + 92; c.keyId = "K"; c.key = "S"; c.gigabytes = 2.0;
    if (auto* w = modal()) { w->getTextEditor ("codice")->setText (permit::write (c, secret)); w->exitModalState (1); }
    check (waitFor ([&] { return mc.pass.canPlay() && modal() == nullptr; }, 2000) && mc.pass.daysLeft() == 92, "the good one: 92 days");
    check (waitFor ([&] { return mc.shelf != nullptr && mc.shelf->state().known; }, 5000), "the space answers");
    mc.togglePlay();
    check (waitFor ([&] { return mc.engine.isPlaying(); }, 3000), "it plays");
    pump (500); mc.engine.pause(); pump (200);

    const auto id = mc.currentSongId;
    mc.engine.setStemGainDb (2, -6.0f);
    mc.syncCurrentSong();
    const auto was = *mc.songOf (id);
    const auto list = mc.library.addSetlist ("Domenica");
    mc.library.findSetlist (list)->songIds.add (id);
    mc.library.saveSetlist (*mc.library.findSetlist (list));
    mc.setlistPanel.selectSetlist (list);
    mc.setlistToCloud();
    auto quiet = [&] { const auto s = mc.shelf->state(); return s.doing.isEmpty() && s.waiting == 0; };
    pump (50);
    check (waitFor (quiet, 240000), "the setlist goes up");
    pump (200);
    auto st = mc.shelf->state();
    juce::int64 wavs = 0; for (const auto& x : files) wavs += x.getSize();
    std::printf ("      %d songs, %d setlists, %.1f MB (the WAVs: %.1f) %s\n", (int) st.songs.size(), (int) st.setlists.size(), (double) st.used / 1e6, (double) wavs / 1e6, st.error.toRawUTF8());
    check (st.songs.size() == 1 && st.songs[0].title == "Gloria a Te" && st.setlists.size() == 1 && st.setlists[0].title == "Domenica", "one song, one setlist");
    check (st.used < wavs / 4, "much smaller than the WAVs");
    mc.shelf->send (was); pump (50); waitFor (quiet, 240000); pump (100);
    check (mc.shelf->state().songs.size() == 1 && std::abs ((double) (mc.shelf->state().used - st.used)) < 2000.0, "sent again: in place of the one before");

    // another computer: nothing here
    mc.library.removeSetlist (list); mc.library.removeSong (id);
    mc.engine.loadSong ({}, {}); mc.currentSongId.clear();
    folder.deleteRecursively();
    mc.setlistPanel.refresh();
    check (mc.library.songs().empty(), "an empty library");
    mc.shelf->fetchSetlist ("Domenica"); pump (50);
    check (waitFor (quiet, 60000), "the setlist comes down");
    check (waitFor ([&] { return mc.library.songs().size() == 1; }, 3000), "with its song");
    pump (300);
    std::printf ("      [%s] [%s]\n", mc.transientStatus.toRawUTF8(), mc.shelf->state().error.toRawUTF8());
    const auto* sl = mc.library.findSetlist (mc.setlistPanel.currentSetlistId());
    check (sl != nullptr && sl->name == "Domenica" && sl->songIds.size() == 1, "the setlist is chosen");
    if (sl != nullptr && sl->songIds.size() == 1)
    {
        mc.loadSongById (sl->songIds[0]);
        check (waitFor ([&] { return mc.engine.numStems() == 4; }, 8000), "the song opens");
        const auto& now = mc.engine.getSong();
        check (now.title == was.title && now.tracks.size() == was.tracks.size() && std::abs (now.tracks[2].gainDb + 6.0f) < 0.01f, "levels and tracks are the same");
        check (juce::String (now.tracks[2].file).endsWith (".ogg") && juce::File (juce::String (now.tracks[2].file)).existsAsFile(), "its files are here");
        // the same sound at the same moment
        double worst = 0.0;
        for (int k = 2; k < 4; ++k)
        {
            auto a = disk::openReader (stems.getChildFile (files[k].getFileName()), 65536), b = disk::openReader (juce::File (juce::String (now.tracks[(size_t) k].file)), 65536);
            if (a == nullptr || b == nullptr) { check (false, "readable"); continue; }
            check (std::abs (a->lengthInSamples - b->lengthInSamples) <= 1, "same length");
            const int n = 48000 * 4; const juce::int64 at = a->lengthInSamples / 2;
            juce::AudioBuffer<float> x (2, n), y (2, n); a->read (&x, 0, n, at, true, true); b->read (&y, 0, n, at, true, true);
            double e = 0, d = 0; for (int i = 0; i < n; ++i) { const double p = x.getSample (0, i), q = p - y.getSample (0, i); e += p * p; d += q * q; }
            if (e > 1e-6) worst = juce::jmax (worst, d / e);
        }
        std::printf ("      difference %.1f dB\n", 10.0 * std::log10 (worst + 1e-12));
        check (worst < 0.05, "the sound is the same, in the same place");
        mc.togglePlay();
        check (waitFor ([&] { return mc.engine.isPlaying(); }, 3000), "and it plays");
        pump (1500);
        mc.engine.pause();
    }
    showSettingsWindow (mc, SettingsPage::Cloud);
    pump (1500);
    for (int i = 0; i < juce::TopLevelWindow::getNumTopLevelWindows(); ++i)
        if (auto* w = juce::TopLevelWindow::getTopLevelWindow (i); w->getName() == "Impostazioni") { shot (*w, "cloud"); w->exitModalState (0); }
    pump (300);

    // over: everything is still here, only Play stops
    mc.pass.load (permit::today() + 93);
    mc.togglePlay(); pump (300);
    check (mc.pass.state() == permit::Pass::Expired && ! mc.engine.isPlaying() && modal() != nullptr, "93 days later it does not play");
    if (auto* w = modal()) { shot (*w, "scaduto"); w->exitModalState (0); }
    pump (200);
    std::printf (bad == 0 ? "Cloud: all good.\n" : "Cloud: %d wrong.\n", bad);
    return bad;
}
#endif

int main (int argc, char** argv)
{
    const juce::File stems (argc > 1 ? argv[1] : ".");
    const juce::File pics (argc > 2 ? argv[2] : "");
    juce::ScopedJuceInitialiser_GUI init;
   #if PBC_FREE_PITCH
    juce::MemoryBlock codeSecret, codePublic;
    if (argc > 3 && juce::String (argv[3]) == "cloud") // with fake_b2.py: SEQUENZE_B2=http://127.0.0.1:<port>
    {
        permit::newKeys (codeSecret, codePublic);
        ::setenv ("SEQUENZE_CHIAVE_PROVA", codePublic.toBase64Encoding().toRawUTF8(), 1);
    }
   #endif
    songinfo::Writer::writes = true; // (Sequenze Libera only reads them: here they are tried all the same)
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
        auto memory = [] (const char* when)
        {
            rusage u {};
            getrusage (RUSAGE_SELF, &u);
           #if JUCE_MAC
            u.ru_maxrss /= 1024;
           #endif
            std::printf ("memoria %s: %ld MB\n", when, (long) u.ru_maxrss / 1024);
        };
        memory ("app vuota");

       #if PBC_FREE_PITCH
        if (argc > 3 && juce::String (argv[3]) == "cloud") { const int r = cloudTrial (*mc, stems, pics, codeSecret); return r; }
       #endif
        if (argc > 3 && juce::String (argv[3]) == "disco") // a slow disk: LD_PRELOAD=libhdd.so ui_bench <folder of folders> <pics> disco
        {
            diskTrial (*mc, stems, w);
            return 0;
        }
        if (argc > 3 && juce::String (argv[3]) == "scelte") // one song after the other: how long is the window stuck each time
        {
            juce::StringArray ids;
            for (const auto& d : stems.findChildFiles (juce::File::findDirectories, false))
            {
                auto files = d.findChildFiles (juce::File::findFiles, false, "*.wav;*.mp3;*.m4a");
                files.sort();
                auto song = mc->songFromFiles (files, d.getFileName(), 120.0, 0.0, "C", pbc::TimeSignature { 4, 4 }, {}, {}, {});
                song.analysed = true;
                ids.add (mc->addToLibrary (song));
            }
            auto turn = [&] (int times)
            {
                std::vector<double> stuck;
                for (int k = 0; k < times; ++k)
                {
                    const auto id = ids[k % ids.size()];
                    double most = 0.0;
                    for (bool first = true; mc->currentSongId != id; first = false)
                    {
                        const double t0 = juce::Time::getMillisecondCounterHiRes();
                        if (first) mc->loadSongById (id); else mc->timerCallback();
                        most = juce::jmax (most, juce::Time::getMillisecondCounterHiRes() - t0);
                        if (mc->currentSongId != id) juce::Thread::sleep (5);
                    }
                    stuck.push_back (most);
                    pump (60);
                }
                std::sort (stuck.begin(), stuck.end());
                std::printf ("%d scelte: ferma %.0f ms di solito, %.0f al massimo\n", times, stuck[stuck.size() / 2], stuck.back());
            };
            turn (12); // the waves, the first time
            for (int t = 0; t < 3000 && mc->peakBuilder != nullptr && mc->peakBuilder->isThreadRunning(); ++t) pump (100);
            turn (12);
            measure ("scelte profilo", 1, w);
            turn (30);
            return 0;
        }
        if (argc > 3 && juce::String (argv[3]) == "fluido") // the heaviest song he has: 44 tracks, 30 blocks, playing in each skin
        {
            auto files = stems.findChildFiles (juce::File::findFiles, false, "*.wav;*.mp3;*.flac");
            files.sort();
            auto song = mc->songFromFiles (files, "Pesante", 120.0, 0.0, "C", pbc::TimeSignature { 4, 4 }, {}, {}, {});
            song.analysed = true;
            song.sections.clear();
            for (int k = 0; k < 30; ++k)
            {
                pbc::Section sc; sc.startBar = k * 4; sc.lengthBars = 4;
                song.sections.push_back (sc);
                pbc::setSectionPart (song, k, k % 3 == 0 ? pbc::Strofa : k % 3 == 1 ? pbc::Ritornello : pbc::Bridge);
            }
            mc->loadSongById (mc->addToLibrary (song));
            for (int t = 0; t < 3000 && (mc->currentSongId.isEmpty() || (mc->peakBuilder != nullptr && mc->peakBuilder->isThreadRunning())); ++t) pump (100);
            memory ("44 tracce, onde fatte");
            for (const auto& s : juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("SKINS", "0,3,4"), ",", ""))
            {
                mc->settings.skin = s.getIntValue();
                mc->setSkin (s.getIntValue());
                mc->setSize (1440, 900);
                for (const bool hidden : { false, true })
                {
                    mc->setTimelineHidden (hidden);
                    pump (1000);
                    const auto n = "skin" + s + (hidden ? " chiusa" : " aperta");
                    measure (("ferma " + n).toRawUTF8(), 4000, w);
                    mc->engine.play();
                    pump (1000);
                    measure (("suona " + n).toRawUTF8(), 8000, w);
                    screen (pics.getChildFile ("schermo-" + n.replaceCharacter (' ', '-') + ".png"));
                    mc->engine.stop();
                    pump (300);
                }
            }
            memory ("44 tracce, dopo aver suonato");
            return 0;
        }
        if (argc > 3 && juce::String (argv[3]) == "tavole") // pictures of every skin: SKINS=0,1,2
        {
            for (int k = 0; k < ui::skinCount; ++k)
            {
                juce::FileOutputStream o (pics.getChildFile ("icona" + juce::String (k) + ".png"));
                o.setPosition (0); o.truncate();
                juce::PNGImageFormat().writeImageToStream (ui::appIcon ((ui::Skin) k, 1024), o);
                if (k == 0) { juce::FileOutputStream f (pics.getChildFile ("icona-file.png")); juce::PNGImageFormat().writeImageToStream (ui::appIcon (ui::Skin::Sequenze, 1024, false), f); }
            }
            const auto list = juce::StringArray::fromTokens (juce::SystemStats::getEnvironmentVariable ("SKINS", "0,1,2"), ",", "");
            for (const auto& s : list)
            {
                mc->settings.skin = s.getIntValue();
                mc->setSkin (s.getIntValue());
                mc->setSize (1440, 900);
                pump (300);
                shot (*mc, pics.getChildFile ("skin" + s + "-benvenuto.png"));
            }
            const auto work = pics.getChildFile ("Spirito Santo");
            work.createDirectory();
            const auto many = juce::SystemStats::getEnvironmentVariable ("TRACKS", "7").getIntValue();
            auto wavs = stems.findChildFiles (juce::File::findFiles, false, "*.wav");
            wavs.sort();
            juce::Array<juce::File> fs;
            for (int i = 0; i < juce::jmin (many, wavs.size()); ++i)
            {
                const auto to = work.getChildFile (wavs[i].getFileName().fromFirstOccurrenceOf (" ", false, false));
                wavs[i].copyFileTo (to);
                fs.add (to);
            }
            auto plain = [&] (const char* title, const char* key, double bpm, double seconds)
            {
                pbc::Song e;
                e.title = title; e.key = key; e.analysed = true; e.lengthSeconds = seconds;
                e.tempo = pbc::TempoMap (bpm, { 4, 4 }, 0.0);
                pbc::Track t; t.name = "x"; t.file = "/x.wav"; e.tracks.push_back (t);
                mc->addToLibrary (e);
            };
            mc->setlistPanel.setlistId = mc->library.addSetlist ("Domenica 0612");
            mc->setlistPanel.refresh();
            plain ("Center", "F", 66, 469);
            auto one = mc->songFromFiles (fs, "Spirito Santo", 128, 0.0, "Bb", pbc::TimeSignature { 4, 4 }, "Autore", "Album", {});
            one.analysed = true;
            {
                one.sections.clear();
                const std::pair<int, int> parts[] = { { pbc::CountIn, 2 }, { pbc::Intro, 6 }, { pbc::Strofa, 16 }, { pbc::Strofa, 14 }, { pbc::Ritornello, 8 }, { pbc::Ritornello, 8 }, { pbc::Instrumental, 4 }, { pbc::Ritornello, 12 } };
                int bar = 0;
                for (const auto& [part, len] : parts)
                {
                    pbc::Section sc; sc.startBar = bar; sc.lengthBars = len; bar += len;
                    one.sections.push_back (sc);
                    pbc::setSectionPart (one, (int) one.sections.size() - 1, part);
                }
            }
            const auto id = mc->addToLibrary (one);
            plain ("No One Like The Lord", "E", 72, 500);
            { auto l = mc->library.songs().back(); juce::Image c (juce::Image::RGB, 200, 200, true); { juce::Graphics gg (c); gg.fillAll (juce::Colours::orange.darker()); } if (juce::SystemStats::getEnvironmentVariable ("COVER", "") == "1") { l.song.cover = songinfo::saveCover (mc->library, c); mc->library.updateSong (l.id, l.song); } }
            plain ("Holy Forever", "F", 72, 323);
            plain ("Gratitude", "B", 78, 545);
            plain ("Raise a Hallelujah", "Db", 82.0021, 467);
            mc->loadSongById (id);
            for (int t = 0; t < 600 && mc->peakBuilder->isThreadRunning(); ++t) pump (100);
            mc->setlistPanel.setlistTab.onClick();
            mc->engine.setPadGainDb (-3.0f);
            for (const auto& s : list)
            {
                mc->settings.skin = s.getIntValue();
                mc->setSkin (s.getIntValue());
                for (const auto& [w1, h1] : { std::pair<int, int> { 1440, 900 }, { 1100, 600 }, { 1710, 1112 } })
                {
                    const auto name = "skin" + s + "-" + juce::String (w1) + "-";
                    mc->setSize (w1, h1);
                    mc->timeline.zoomToFit();
                    pump (300);
                    shot (*mc, pics.getChildFile (name + "scaletta.png"));
                    mc->setlistPanel.libraryTab.onClick();
                    pump (150);
                    shot (*mc, pics.getChildFile (name + "libreria.png"));
                    mc->setlistPanel.setlistTab.onClick();
                    mc->editButton.setOn (true); mc->editButton.onClick();
                    
                    pump (500);
                    shot (*mc, pics.getChildFile (name + "edit.png"));
                    mc->editButton.setOn (false); mc->editButton.onClick();
                    
                    mc->setTimelineHidden (true);
                    pump (200);
                    shot (*mc, pics.getChildFile (name + "chiusa.png"));
                    mc->setTimelineHidden (false);
                }
            }
            mc->setSkin (0);
            return 0;
        }
       #if __has_include("SettingsView.h")
        if (argc > 3 && juce::String (argv[3]) == "check") // the app used as a person would
        {
            int bad = 0;
            auto check = [&bad] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += ok ? 0 : 1; };
            auto waitFor = [] (std::function<bool()> f, int ms) { for (int t = 0; t < ms && ! f(); t += 20) pump (20); return f(); };
            // everything you press: at least 24 x 24, and no two on top of each other
            juce::Component* const padMore = &mc->padMoreButton;
            auto targets = [&bad, padMore] (juce::Component& root, const juce::String& where)
            {
                std::vector<std::pair<juce::Component*, juce::Rectangle<int>>> all;
                std::function<void (juce::Component&)> walk = [&] (juce::Component& c)
                {
                    for (auto* k : c.getChildren())
                        if (k->isVisible())
                        {
                            if (dynamic_cast<ui::IconButton*> (k) != nullptr || dynamic_cast<juce::ComboBox*> (k) != nullptr) all.push_back ({ k, root.getLocalArea (k, k->getLocalBounds()) });
                            else walk (*k);
                        }
                };
                walk (root);
                int wrong = 0;
                for (size_t i = 0; i < all.size(); ++i)
                {
                    const auto a = all[i].second;
                    if (a.getWidth() < 24 || a.getHeight() < 24) { ++wrong; std::printf ("      small %s\n", a.toString().toRawUTF8()); }
                    for (size_t j = i + 1; j < all.size(); ++j)
                        if (a.intersects (all[j].second) && ! (ui::board() && a.getIntersection (all[j].second).getWidth() <= 24 && (all[i].first == padMore || all[j].first == padMore))) { // (the small disc sits on Pad's edge)
                            ++wrong; std::printf ("      overlap %s / %s\n", a.toString().toRawUTF8(), all[j].second.toString().toRawUTF8()); }
                }
                std::printf ("%s  %d buttons, big enough and apart: %s\n", wrong == 0 ? "ok  " : "FAIL", (int) all.size(), where.toRawUTF8());
                bad += wrong > 0;
            };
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
                std::printf ("      title: [%s]\n", w->getTextEditorContents ("title").toRawUTF8());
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
                for (int p = 0; p < 8; ++p)
                {
                    showSettingsWindow (*mc, (SettingsPage) p);
                    pump (300);
                    if (modal() != nullptr) { if (k >= 3) shot (*modal(), pics.getChildFile ("impostazioni-" + juce::String (k) + "-" + juce::String (p) + ".png")); modal()->exitModalState (0); }
                    pump (200);
                }
            }
            check (true, "settings opened and closed in every skin");

            // a 6/8 song without a click track, loaded as 120 BPM 4/4: the ONE tapped while it plays
            {
                const auto dir = pics.getChildFile ("Sei ottavi");
                dir.createDirectory();
                const double bpm = 72.0, start = 0.41;
                juce::Random rnd (5);
                juce::Array<juce::File> fs;
                for (int n = 0; n < 3; ++n)
                {
                    juce::AudioBuffer<float> b (1, 48000 * 60);
                    b.clear();
                    auto* x = b.getWritePointer (0);
                    if (n == 1) for (int i = 0; i < b.getNumSamples(); ++i) x[i] = 0.15f * (float) std::sin (0.03 * i);
                    for (int e = 0; n != 1; ++e)
                    {
                        const int at = (int) ((start + e * 30.0 / bpm) * 48000.0);
                        if (at + 5000 > b.getNumSamples()) break;
                        if (n == 0 ? e % 48 != 45 : (e < 12 || (e % 6 != 0 && rnd.nextInt (10) < 4))) continue;
                        for (int i = 0; i < 4000; ++i) x[at + i] += (e % 6 == 0 ? 0.5f : 0.2f) * (rnd.nextFloat() * 2.0f - 1.0f) * std::exp (-(float) i / 900.0f);
                    }
                    const auto f = dir.getChildFile (n == 0 ? "GUIDA D.wav" : n == 1 ? "D TRACKS.wav" : "PERC.wav");
                    f.deleteFile();
                    juce::WavAudioFormat wav;
                    std::unique_ptr<juce::AudioFormatWriter> wr (wav.createWriterFor (new juce::FileOutputStream (f), 48000.0, 1, 24, {}, 0));
                    wr->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
                    fs.add (f);
                }
                mc->loadSongFromFiles (fs, "Gratitude", 78.0, 0.0, "B", pbc::TimeSignature { 6, 8 });
                waitFor ([&] { return ! mc->isAnalysing(); }, 60000);
                check (mc->engine.getSong().tempo.timeSignature().denominator == 8 && std::abs (mc->engine.getSong().tempo.initialBpm() - 78.0) < 0.01, "78 in 6/8 chosen at import stays, without a click");
                {   // author, album, cover, and the ".sequenza" file: another computer finds the work
                    juce::Image art (juce::Image::RGB, 900, 700, true);
                    { juce::Graphics g (art); g.setGradientFill ({ juce::Colours::orange, 0, 0, juce::Colours::purple, 900, 700, false }); g.fillAll(); }
                    {
                        const auto first = mc->currentSong();
                        mc->library.removeSong (first);
                        mc->setlistPanel.onSongRemovedFromLibrary (first);
                    }
                    for (const auto& f : dir.findChildFiles (juce::File::findFiles, false, "*.sequenza")) f.deleteFile();
                    mc->loadSongFromFiles (fs, "Gratitude", 78.0, 0.0, "B", pbc::TimeSignature { 6, 8 }, "Brandon Lake", "House of Miracles", art);
                    waitFor ([&] { return ! mc->isAnalysing(); }, 60000);
                    const auto id = mc->currentSong();
                    auto& song = mc->engine.songForEditing();
                    song.sections.clear();
                    for (int k = 0; k < 4; ++k) { pbc::Section x; x.startBar = k * 6; x.lengthBars = 6; song.sections.push_back (x); }
                    song.ensureSectionIds();
                    const int parts[] = { pbc::Intro, pbc::Strofa, pbc::Ritornello, pbc::Bridge };
                    for (int k = 0; k < 4; ++k) pbc::setSectionPart (song, k, parts[k]);
                    song.newArrangementFromCurrent ("Domenica");
                    song.editableArrangement().blocks = { song.sections[2].id, song.sections[0].id, song.sections[2].id };
                    song.tracks[2].gainDb = -4.5f;
                    song.userEditedStructure = true;
                    mc->engine.notifyStructureChanged();
                    mc->syncCurrentSong();
                    {   // 20 outputs: guide on 1, the others after it; by hand stays by hand
                        const auto& t = mc->engine.getSong().tracks;
                        check (t[0].monoOutput == 0 && t[1].monoOutput == 1 && t[2].monoOutput == 2 && mc->engine.stemMonoOutput (2) == 2, "one mono output per track, by itself");
                        mc->mixer.stemStrips[2]->onOutput (9);
                        mc->applyOutputs();
                        check (mc->engine.stemMonoOutput (2) == 9, "an output chosen by hand stays");
                        mc->spreadOutputs();
                        check (mc->engine.stemMonoOutput (2) == 2, "and the button puts them back");
                    }
                    const auto file = dir.getChildFile ("Gratitude.sequenza");
                    check (waitFor ([&] { return file.loadFileAsString().contains ("Domenica"); }, 20000), "the file of the song appears by itself in its folder");
                    check (! file.loadFileAsString().contains (dir.getFullPathName()), "without the paths of this computer");

                    const auto away = pics.getChildFile ("altro mac"), tracks = away.getChildFile ("Disco").getChildFile ("Gratitude");
                    away.deleteRecursively();
                    dir.copyDirectoryTo (tracks);
                    Library other (away.getChildFile ("Sequenze"));
                    juce::Array<juce::File> there;
                    for (const auto& f : fs) there.add (tracks.getChildFile (f.getFileName()));
                    const auto found = songinfo::sidecarFor (there);
                    const auto back = songinfo::fromSidecar (other, found);
                    check (back.has_value() && back->artist == "Brandon Lake" && back->album == "House of Miracles" && back->key == "B" && back->sections.size() == 4
                               && back->arrangements.size() == 1 && back->arrangements[0].blocks.size() == 3 && std::abs (back->tracks[2].gainDb + 4.5f) < 0.01f
                               && std::abs (back->tempo.initialBpm() - 78.0) < 1.0e-6 && back->tempo.timeSignature().denominator == 8, "on another computer: grid, parts, arrangement, levels, author");
                    check (back.has_value() && juce::File (juce::String (back->tracks[0].file)).getParentDirectory() == tracks && songinfo::cover (other, back->cover).getWidth() == 500, "its own tracks, and the cover");

                    // changed on that computer while this one changed it too: nobody's work is lost
                    {
                        auto theirs = *back;
                        theirs.title = "Gratitude";
                        theirs.sections[1].name = "Altrove";
                        file.replaceWithText (songinfo::toSidecar (other, theirs, tracks, 12345));
                    }
                    mc->engine.songForEditing().tracks[2].gainDb = -7.0f;
                    mc->syncCurrentSong();
                    check (waitFor ([&] { return dir.getChildFile ("Gratitude (precedente).sequenza").existsAsFile(); }, 20000)
                               && songinfo::fromSidecar (mc->library, file)->tracks[2].gainDb < -6.9f
                               && dir.getChildFile ("Gratitude (precedente).sequenza").loadFileAsString().contains ("12345"), "work done elsewhere is kept beside");
                    mc->engine.songForEditing().title = "Gratitude live";
                    mc->syncCurrentSong();
                    check (waitFor ([&] { return dir.getChildFile ("Gratitude live.sequenza").existsAsFile(); }, 20000) && ! file.existsAsFile(), "a new title: the file follows");

                    // dropped back in: the same song of the library, not a second one
                    const auto count = mc->library.songs().size();
                    mc->engine.songForEditing().sections[0].lengthBars = 5;
                    mc->openSidecar (dir.getChildFile ("Gratitude live.sequenza"));
                    check (mc->library.songs().size() == count && mc->currentSong() == id && mc->engine.getSong().sections[0].lengthBars == 6, "opened: its place in the library is the same");
                    mc->askSongDetails (fs);
                    pump (400);
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("usa.png")); modal()->exitModalState (0); }
                    pump (200);
                    mc->lastFolder = dir;
                    mc->askNewSong (fs);
                    pump (400);
                    if (auto* d = dynamic_cast<ui::Dialog*> (modal())) check (d->getTextEditor ("title")->hasKeyboardFocus (true), "a window with fields: you can type at once");
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("nuovo.png")); modal()->exitModalState (0); }
                    {
                        const auto was = mc->currentSongId;
                        pbc::Song e;
                        e.title = "Vuota piegata"; e.analysed = true; e.generatedGuide = true;
                        const auto id = mc->library.addSong (e);
                        mc->loadSongById (id);
                        pump (200);
                        const bool hid = mc->settings.timelineHidden;
                        mc->timeline.setEditMode (true);
                        for (bool folded : { true, false })
                        {
                            mc->setTimelineHidden (folded);
                            pump (150);
                            auto& t = mc->timeline;
                            check (t.addLoopButton.isVisible() && t.addPartButton.isVisible() && ! t.addLoopButton.getBounds().intersects (t.addPartButton.getBounds()), "+ Loop and + Parte apart");
                            if (folded) shot (t, pics.getChildFile ("piegata.png"));
                            targets (*mc, folded ? "empty song, folded" : "empty song");
                        }
                        mc->timeline.setEditMode (false);
                        mc->setTimelineHidden (hid);
                        mc->loadSongById (was);
                        pump (200);
                        mc->library.removeSong (id);
                        mc->setlistPanel.refresh();
                    }
                    pump (200);
                    showSongWindow (*mc);
                    pump (500);
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("canzone.png")); modal()->exitModalState (0); }
                    pump (200);

                    struct Extra { const char *title, *artist, *album, *key; double bpm; };
                    juce::StringArray made;
                    for (const auto& x : std::vector<Extra> { { "Holy Forever", "Chris Tomlin", "Always", "C", 72 }, { "Goodness of God", "Bethel Music", "Victory", "Ab", 63 },
                                                              { "Praise You Anywhere", "Brandon Lake", "Coat of Many Colors", "Bb", 76 }, { "Center", "Bethel Music", "Moments", "F", 66 },
                                                              { "Noel", "Chris Tomlin", "Holy Roar", "F#m", 69 }, { "Nuovo brano", "", "", "", 120 } })
                    {
                        pbc::Song e;
                        e.title = x.title; e.artist = x.artist; e.album = x.album; e.key = x.key;
                        e.tempo = pbc::TempoMap (x.bpm, { 4, 4 }, 0.0);
                        e.lengthSeconds = 300; e.analysed = true;
                        made.add (mc->library.addSong (e));
                    }
                    auto& panel = mc->setlistPanel;
                    panel.libraryTab.onClick();
                    for (int by = 0; by < 5; ++by)
                    {
                        panel.setSort (by);
                        pump (100);
                        shot (panel, pics.getChildFile ("libreria-" + juce::String (by) + ".png"));
                    }
                    panel.setSort (1);
                    const auto ids = panel.visibleIds();
                    check (ids[0] == "#Bethel Music" && ids.indexOf ("#Brandon Lake") > 0 && ids.indexOf ("#Senza autore") > ids.indexOf ("#Chris Tomlin"), "the library by author");
                    const auto before = panel.visibleIds().size();
                    panel.fold ("Bethel Music");
                    check (panel.visibleIds().size() == before - 2, "a group folds");
                    panel.fold ("Bethel Music");
                    panel.setSort (4);
                    const auto k = panel.visibleIds();
                    check (k.indexOf ("#G# / Ab") > k.indexOf ("#C") && k.indexOf ("#F# / Gb minore") > k.indexOf ("#B"), "by original key");
                    panel.setSort (0);
                    {
                        // a new installation has no setlist, and opening the app again and again adds none
                        const auto fresh = pics.getChildFile ("nuova-installazione");
                        fresh.deleteRecursively();
                        for (int i = 0; i < 3; ++i)
                        {
                            Library l (fresh);
                            SetlistPanel p (l);
                            l.loadAll();
                            p.refresh();
                            p.setSize (270, 500);
                            check (l.setlists().empty() && fresh.getChildFile ("Scalette").getNumberOfChildFiles (juce::File::findFiles) == 0, "a new installation has no setlists");
                            if (i == 0) shot (p, pics.getChildFile ("nuova-installazione.png"));
                        }
                        Library l (fresh);
                        const auto one = l.addSetlist ("Domenica 0612");
                        pbc::Song so; so.title = "Uno";
                        l.findSetlist (one)->songIds.add (l.addSong (so));
                        for (int i = 0; i < 4; ++i) l.addSetlist ("Scaletta");
                        SetlistPanel p (l);
                        p.refresh();
                        p.setSize (270, 500);
                        mc->addAndMakeVisible (p);
                        p.toFront (false);
                        pump (100);
                        p.setlistBox.showPopup();
                        pump (400);
                        for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                            if (auto* c = juce::Desktop::getInstance().getComponent (i); c != mc->getTopLevelComponent())
                                shot (*c, pics.getChildFile ("menu-" + juce::String (i) + ".png"));
                        p.setlistBox.hidePopup();
                        pump (100);
                        check (p.emptySetlists().size() == 4, "the empty setlists are found");
                        p.removeSetlists (p.emptySetlists());
                        check (l.setlists().size() == 1 && l.setlists()[0].id == one, "only the empty ones go");
                    }
                    panel.setlistTab.onClick();
                    for (const auto& m : made) mc->library.removeSong (m);
                    panel.refresh();
                }
                mc->loadSongFromFiles (fs, "Piu sto con te", 120.0, 0.0, "D");
                waitFor ([&] { return ! mc->isAnalysing() && ! mc->peakBuilder->isThreadRunning(); }, 60000);
                mc->engine.startClickFirst();
                pump (300);
                mc->engine.songForEditing().setMeter (6, 8);
                mc->engine.notifyStructureChanged();
                check (mc->engine.prerollTempoPtr.load()->timeSignature().denominator == 8, "the click already running takes the new time signature");
                mc->engine.stopClickFirst();
                mc->editButton.onClick(); // (its state is set by the mouse)
                mc->timeline.setEditMode (true);
                mc->scanRhythm();
                check (waitFor ([&] { return mc->songHits[mc->currentSong()].size() > 30; }, 10000), "the hits of the music are found");
                mc->togglePlay();
                const double bar = 180.0 / bpm;
                for (int k = 2; k < 8; ++k)
                {
                    const double at = start + k * bar + (rnd.nextFloat() - 0.6f) * 0.05;
                    while (mc->engine.positionSecondsSmooth() - 512.0 / 48000.0 < at) pump (1);
                    mc->tapOne();
                }
                check (mc->engine.clickHeld.load(), "the click is silent while tapping");
                check (waitFor ([&] { return mc->taps.empty(); }, 8000), "the taps end by themselves");
                auto off = [&] { const auto& t = mc->engine.getSong().tempo; const double b = t.secondsToBar (start); return (b - std::round (b)) * bar; };
                std::printf ("      %.3f BPM, bar line off by %.1f ms, bar 1 at %.3f\n", mc->engine.getSong().tempo.initialBpm(), off() * 1000.0, mc->engine.getSong().tempo.firstBarSeconds());
                check (mc->engine.isPlaying() && std::abs (mc->engine.getSong().tempo.initialBpm() - bpm) < 0.01 && std::abs (off()) < 0.005, "the grid is on the music, still playing");
                const double was = mc->engine.getSong().tempo.firstBarSeconds();
                check (! mc->timeline.isGridLocked(), "after the taps the grid is open for the arrows");
                mc->timeline.nudgeGrid (0.010);
                pump (200);
                check (std::abs (mc->engine.getSong().tempo.firstBarSeconds() - was - 0.010) < 1e-9 && mc->engine.isPlaying(), "the arrows move it while it plays");
                mc->timeline.nudgeGrid (-0.010);
                for (int i = 0; i < 4; ++i) mc->timeline.zoomBy (1.4, 200.0);
                mc->togglePlay();
                pump (300);
                {
                    // the padlock: closed, the ruler moves the playhead and nothing else
                    auto& tl = mc->timeline;
                    auto mouse = [&] (juce::Point<int> from, juce::Point<int> to)
                    {
                        const auto now = juce::Time::getCurrentTime();
                        auto ev = [&] (juce::Point<int> at, bool moved) { return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at.toFloat(), juce::ModifierKeys::leftButtonModifier,
                                                                                                    0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &tl, &tl, now, from.toFloat(), now, 1, moved); };
                        tl.mouseDown (ev (from, false)); tl.mouseDrag (ev (to, from != to)); tl.mouseUp (ev (to, from != to));
                    };
                    auto first1 = [&] { return mc->engine.getSong().tempo.firstBarSeconds(); };
                    tl.setGridLocked (true);
                    const double had = first1();
                    const auto pos = mc->engine.positionSeconds();
                    mouse ({ 300, 8 }, { 420, 8 });
                    check (std::abs (first1() - had) < 1e-9 && ! tl.nudgeGrid (0.010) && std::abs (first1() - had) < 1e-9, "locked: dragging the ruler and the arrows leave the grid alone");
                    check (std::abs (mc->engine.positionSeconds() - pos) > 0.01, "locked: the ruler moves the playhead");
                    pump (100);
                    shot (*mc, pics.getChildFile ("griglia-chiusa.png"));
                    mouse (tl.gridBox().getCentre(), tl.gridBox().getCentre());
                    check (! tl.isGridLocked(), "a click on the padlock opens it");
                    mouse ({ 300, 8 }, { 300, 8 });
                    check (std::abs (first1() - had) < 1e-9, "open: a click alone moves nothing");
                    mouse ({ 300, 8 }, { 420, 8 });
                    check (std::abs (first1() - had) > 0.05, "open: dragging moves it");
                    mc->engine.songForEditing().tempo.setFirstBarSeconds (had);
                    mc->engine.songForEditing().fitSectionsToAudio();
                    mc->engine.notifyStructureChanged();
                    shot (*mc, pics.getChildFile ("griglia-aperta.png"));
                    tl.setEditMode (true);
                    check (tl.isGridLocked(), "locked again when Edit is opened");
                }
                for (int k = 0; k < ui::skinCount; ++k) { mc->setSkin (k); pump (300); shot (*mc, pics.getChildFile ("sei-edit-" + juce::String (k) + ".png")); }
                mc->timeline.setEditMode (false);
                for (float d = -60.0f; d <= 6.0f; d += 0.5f)
                    if (std::abs (ui::Fader::posToDb (ui::Fader::dbToPos (d)) - d) > 0.01f) check (false, "fader: there and back");
                check (ui::Fader::dbToPos (0.0f) - ui::Fader::dbToPos (-18.0f) > 0.5f, "fader: half of the travel between 0 and -18");
                {
                    // Equilibrio V2: the background follows the cover, and stays dark enough for the grey writing
                    const auto skinWas = ui::currentSkin;
                    mc->setSkin ((int) ui::Skin::EquilibrioV2);
                    pump (200);
                    const auto coverWas = mc->engine.getSong().cover;
                    juce::Image white (juce::Image::RGB, 300, 300, true), red (juce::Image::RGB, 300, 300, true);
                    { juce::Graphics g (white); g.fillAll (juce::Colours::white); }
                    { juce::Graphics g (red); g.fillAll (juce::Colours::red); }
                    mc->engine.songForEditing().cover = songinfo::saveCover (mc->library, red);
                    pump (300);
                    const auto r = mc->glowImage.getPixelAt (mc->glowImage.getWidth() / 2, 4);
                    check (r.getRed() > 2 * r.getBlue() && r.getRed() > 40, "the background takes the colour of the cover");
                    mc->engine.songForEditing().cover = songinfo::saveCover (mc->library, white);
                    pump (300);
                    const auto w = mc->glowImage.getPixelAt (mc->glowImage.getWidth() / 2, 4);
                    check (w.getBrightness() < 0.27f && w.getBrightness() > 0.1f, "a white cover does not light up the window");
                    mc->engine.songForEditing().cover = coverWas;
                    mc->setSkin ((int) skinWas);
                    pump (200);
                }
                {
                    // Tab, as the window gets it: the timeline folds and opens; not while one writes
                    const bool hid = mc->settings.timelineHidden;
                    mc->grabKeyboardFocus();
                    pump (100);
                    auto* peer = mc->getPeer();
                    peer->handleKeyPress (juce::KeyPress (juce::KeyPress::tabKey));
                    check (mc->settings.timelineHidden != hid, "Tab folds the timeline");
                    peer->handleKeyPress (juce::KeyPress (juce::KeyPress::tabKey));
                    check (mc->settings.timelineHidden == hid, "Tab opens it again");
                    juce::TextEditor field;
                    mc->addAndMakeVisible (field);
                    field.setBounds (0, 0, 100, 24);
                    field.grabKeyboardFocus();
                    pump (100);
                    check (field.hasKeyboardFocus (true), "the field has the focus");
                    mc->keyPressed (juce::KeyPress (juce::KeyPress::tabKey));
                    check (mc->settings.timelineHidden == hid, "Tab in a field leaves the timeline alone");
                    mc->removeChildComponent (&field);
                    mc->grabKeyboardFocus();
                }
                {
                    // the menus at the top of the screen
                    juce::DocumentWindow dw ("prova", juce::Colours::black, 0);
                    MenuBar bar (*mc, dw, [] {});
                    int items = 0, off = 0; juce::String names;
                    std::vector<juce::PopupMenu> menus; // (the iterator only looks at them)
                    for (int i = 0; i < bar.getMenuBarNames().size(); ++i) menus.push_back (bar.getMenuForIndex (i, {}));
                    for (const auto& menu : menus)
                        for (juce::PopupMenu::MenuItemIterator it (menu, true); it.next();)
                            if (! it.getItem().isSeparator && it.getItem().subMenu == nullptr) { ++items; off += ! it.getItem().isEnabled; if (! it.getItem().isEnabled) names << it.getItem().text << ", "; if (it.getItem().text.isEmpty()) check (false, "a menu item without a name"); }
                    std::printf ("menu: %d voci, spente: %s\n", items, names.toRawUTF8());
                    check (items > 30 && off < 10, "menu bar: the items are there and can be used");
                    const bool hid = mc->settings.timelineHidden;
                    bar.manager.invokeDirectly (MenuBar::timeline, false);
                    check (mc->settings.timelineHidden != hid, "menu bar: Vista, Timeline");
                    bar.manager.invokeDirectly (MenuBar::timeline, false);
                    bar.manager.invokeDirectly (MenuBar::edit, false);
                    check (mc->timeline.isEditMode(), "menu bar: Modifica le parti");
                    bar.manager.invokeDirectly (MenuBar::edit, false);
                    for (const auto& [id, file] : { std::pair<int, const char*> { MenuBar::about, "menu-informazioni.png" }, { MenuBar::shortcuts, "menu-scorciatoie.png" } })
                    {
                        bar.manager.invokeDirectly (id, false);
                        pump (200);
                        auto* card = juce::Component::getCurrentlyModalComponent();
                        check (card != nullptr, file);
                        if (card != nullptr) { shot (*card, pics.getChildFile (file)); card->exitModalState (0); }
                        pump (100);
                    }
                }
                {
                    // tracks added to the open song: parts, levels and keys stay; the same file twice is not taken; undo
                    auto& eng = mc->engine;
                    eng.stop();
                    const auto was = eng.getSong();
                    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("sequenze-aggiunte");
                    dir.createDirectory();
                    const juce::File src (juce::String (was.tracks[0].file));
                    juce::Array<juce::File> more { dir.getChildFile ("Shaker.wav"), dir.getChildFile ("Click.wav") };
                    for (auto& f : more) src.copyFileTo (f);
                    mc->addTracks (more);
                    pump (300);
                    const auto& now = eng.getSong();
                    check (now.tracks.size() == was.tracks.size() + 2 && eng.numStems() == (int) now.tracks.size(), "added tracks are in the song and in the mixer");
                    check (now.sections.size() == was.sections.size() && now.tempo.initialBpm() == was.tempo.initialBpm(), "added tracks: parts and grid stay");
                    bool click = false; for (const auto& t : was.tracks) click |= t.role == (int) pbc::TrackRole::Click;
                    check (now.tracks.back().muted == click, "a second click comes in muted");
                    check (mc->library.findSong (mc->currentSongId)->song.tracks.size() == now.tracks.size(), "added tracks are saved");
                    mc->addTracks (more);
                    check (eng.getSong().tracks.size() == was.tracks.size() + 2, "the same files are not added twice");
                    mc->trackUndo();
                    mc->undo();
                    pump (300);
                    check (eng.getSong().tracks.size() == was.tracks.size() && eng.numStems() == (int) was.tracks.size(), "undo takes the added tracks away");
                    {
                        // a key made by the app is made again, the new track included
                        auto wait = [&] { for (int k = 0; k < 600 && (mc->transposer != nullptr || ! mc->transposeQueue.empty()); ++k) pump (100); };
                        mc->transpose (mc->currentSongId, 2, false);
                        wait();
                        const size_t versions = eng.getSong().versions.size();
                        auto keys = dir.getChildFile ("Keys nuovo.wav");
                        src.copyFileTo (keys);
                        mc->addTracks ({ keys });
                        wait();
                        const auto& s2 = eng.getSong();
                        const int v = pbc::versionForCode (s2, pbc::transposedCode (2));
                        check (versions > 0 && s2.versions.size() == versions && v >= 0 && s2.versions[(size_t) v].files.size() == s2.tracks.size()
                                   && ! s2.versions[(size_t) v].files.back().empty(), "a transposed key gets the added track too");
                        eng.songForEditing() = was;
                        mc->reloadCurrentSong ({});
                        mc->resetUndo();
                        pump (300);
                        mc->syncCurrentSong();
                    }
                    dir.deleteRecursively();
                }
                {
                    // stopped, on to another part: the one we left goes dark, only the new one is lit
                    auto& sb = mc->sectionBar;
                    mc->engine.stop();
                    mc->engine.locateBlock (1);
                    pump (200);
                    sb.tick();
                    const auto before = sb.lastKey;
                    sb.lastKey = "seen";
                    mc->engine.locateBlock (3);
                    juce::Thread::sleep (40);
                    sb.tick();
                    check (before.isNotEmpty() && sb.lastKey != "seen", "stopped: moving to another part repaints the row");
                    mc->engine.locateBlock (0);
                    pump (100);
                }
                {
                    // two fingers over a fader: the tracks scroll, the level stays
                    auto& mx = mc->mixer;
                    const auto size = mc->getBounds();
                    mc->setSize (1100, 600);
                    mx.container.setSize (mx.viewport.getWidth() + 600, mx.container.getHeight()); // more tracks than room
                    mx.viewport.setScrollBarsShown (false, true);
                    mx.viewport.setViewPosition (0, 0);
                    juce::MouseWheelDetails w; w.deltaX = 0.0f; w.deltaY = -0.4f; w.isReversed = false; w.isSmooth = true; w.isInertial = false;
                    for (auto* strip : { mx.stemStrips[0], mx.masterStrip.get() })
                    {
                        const float db = strip->fader.getDb();
                        const int x = mx.viewport.getViewPositionX();
                        const auto src = juce::Desktop::getInstance().getMainMouseSource();
                        const auto now = juce::Time::getCurrentTime();
                        strip->fader.mouseWheelMove (juce::MouseEvent (src, { 5.0f, 5.0f }, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &strip->fader, &strip->fader, now, { 5.0f, 5.0f }, now, 1, false), w);
                        check (strip->fader.getDb() == db, "trackpad over a fader: the level stays");
                        check (mx.viewport.getViewPositionX() > x, "trackpad over a fader: the tracks scroll");
                    }
                    check (mx.stemStrips[0]->outputBox.isVisible() && mx.stemStrips[0]->outputBox.getHeight() >= 24, "the output of a track is always there");
                    mc->setBounds (size);
                    mx.viewport.setViewPosition (0, 0);
                    mx.resized();
                }
                if (! ui::board()) check (mc->sectionBar.chipX (0) + mc->sectionBar.scrollX == (float) (mc->sectionBar.getWidth() - mc->sectionBar.chipsRight()), "as much room on the left of the blocks as on the right");
                for (int k = 0; k < ui::skinCount; ++k)
                    for (const auto& [w1, h1] : { std::pair<int, int> { 1100, 600 }, { 1440, 860 } })
                    {
                        mc->setSkin (k);
                        mc->setSize (w1, h1);
                        mc->editButton.setOn (true); mc->editButton.onClick();
                        targets (*mc, "song, " + juce::String (ui::skinName ((ui::Skin) k)) + " " + juce::String (w1));
                        mc->editButton.setOn (false); mc->editButton.onClick();
                    }
                mc->mixer.stemStrips[0]->muteButton.setOn (true); mc->mixer.stemStrips[0]->muteButton.onClick();
                {
                    // one song, its keys inside; every setlist with its own
                    auto& lib = mc->library;
                    const auto id = mc->currentSongId;
                    const auto beforeAll = mc->setlistPanel.currentSetlistId();
                    const auto s1 = lib.addSetlist ("Domenica"), s2 = lib.addSetlist ("Giovedi");
                    for (const auto& x : { s1, s2 }) { mc->setlistPanel.selectSetlist (x); mc->setlistPanel.addToSetlist (id); }
                    mc->setlistPanel.selectSetlist (s1);
                    mc->setlistPanel.setlistTab.onClick();
                    mc->transpose (id, 2, true);
                    mc->transpose (id, -1, false); // waits its turn
                    check (mc->transposeQueue.size() == 1, "a second key waits");
                    pump (300);
                    check (! mc->setlistPanel.keyShown (id, mc->engine.getSong()).ready, "a key in preparation is marked");
                    check (waitFor ([&] { return mc->transposer == nullptr && mc->transposeQueue.empty() && mc->engine.getSong().versions.size() == 2; }, 240000), "both keys made");
                    pump (300);
                    check (mc->engine.getSong().currentKey() == "E" && mc->setlistPanel.keyShown (id, mc->engine.getSong()).text == "E", "it plays in E, and the list says E");
                    mc->setlistPanel.selectSetlist (s2);
                    check (mc->setlistPanel.keyShown (id, mc->engine.getSong()).text == "D", "the other setlist still says D");
                    mc->loadSongById (id);
                    check (mc->engine.getSong().currentKey() == "D", "and plays it in D");
                    mc->setlistPanel.selectSetlist (s1);
                    mc->loadSongById (id);
                    check (mc->engine.getSong().currentKey() == "E", "back in the first setlist: E");
                    { Library again (lib.rootFolder()); again.loadAll(); check (again.findSetlist (s1)->keyOf (id) == "t+2" && again.findSetlist (s2)->keyOf (id) == "o", "the keys are saved with the setlists"); }

                    // the same multitrack loaded a second time, in the setlist too
                    mc->syncCurrentSong();
                    auto copy = lib.findSong (id)->song;
                    copy.versions.erase (copy.versions.begin()); copy.activeVersion = 0; copy.artist = "Autore";
                    const auto twin = lib.addSong (copy);
                    mc->setlistPanel.selectSetlist (s2);
                    mc->setlistPanel.addToSetlist (id);   // off
                    mc->setlistPanel.addToSetlist (twin); // the copy instead, in Db
                    check (mc->setlistPanel.keyShown (twin, copy).text == "Db", "a song goes into the setlist with its key");
                    const auto songsBefore = lib.songs().size();
                    const auto partsBefore = lib.findSong (id)->song.sections.size();
                    mc->askMerge (id, twin);
                    pump (200);
                    check (modal() != nullptr, "it asks whose work to keep");
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("unisci.png")); modal()->exitModalState (0); }
                    pump (100);
                    mc->mergeSongs (id, twin);
                    pump (200);
                    const auto& one = lib.findSong (id)->song;
                    check (lib.songs().size() == songsBefore - 1 && lib.findSong (twin) == nullptr && one.versions.size() == 2 && one.sections.size() == partsBefore && one.artist == "Autore", "two copies become one song");
                    check (lib.findSetlist (s2)->songIds.contains (id) && mc->setlistPanel.keyShown (id, one).text == "Db", "the setlist keeps its key");
                    check (mc->currentSongId == id && mc->engine.getSong().currentKey() == "Db", "and it is loaded in that key");
                    check (lib.rootFolder().getChildFile ("Unite").getNumberOfChildFiles (juce::File::findFiles) == 1, "the copy is kept aside");

                    {
                        // the timeline folded is always the whole song; the blocks change only in Edit
                        {
                            const bool was = mc->settings.timelineHidden;
                            mc->setTimelineHidden (true);
                            const double whole = mc->timeline.pxPerBar;
                            mc->timeline.zoomBy (3.0, 500.0);
                            check (std::abs (mc->timeline.pxPerBar - whole) < 1.0e-9, "folded: no zoom");
                            mc->setTimelineHidden (false);
                            mc->timeline.zoomBy (3.0, 500.0);
                            check (mc->timeline.pxPerBar > whole * 1.5, "open: it zooms");
                            mc->setTimelineHidden (true);
                            check (std::abs (mc->timeline.pxPerBar - whole) < 1.0e-6, "folded again: the whole song again");
                            mc->setTimelineHidden (was);
                            auto& sb = mc->sectionBar;
                            auto ev = [&] (float x, float fromX, bool right, bool moved)
                            {
                                const auto now = juce::Time::getCurrentTime();
                                return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { x, 40.0f }, right ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier,
                                                         0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &sb, &sb, now, { fromX, 40.0f }, now, 1, moved);
                            };
                            const float a = (float) sb.blockBounds (0).getX() + 12.0f, b = (float) sb.blockBounds (2).getRight() + 2.0f;
                            const int arr = mc->engine.getSong().activeArrangement, len = (int) mc->engine.playBlocks().size();
                            check (sb.chipIndexAt (sb.blockBounds (len).getX() + 5) < 0, "no + outside Edit");
                            sb.mouseDown (ev (a, a, true, false));
                            pump (200);
                            check (modal() == nullptr, "no menu on a block outside Edit");
                            sb.mouseDown (ev (a, a, false, false)); sb.mouseDrag (ev (b, a, false, true));
                            check (! sb.dragging, "a block is not dragged outside Edit");
                            sb.dragFrom = -1;
                            check (mc->engine.getSong().activeArrangement == arr && (int) mc->engine.playBlocks().size() == len, "nothing changed");
                            mc->editButton.click();
                            sb.mouseDown (ev (a, a, false, false)); sb.mouseDrag (ev (b, a, false, true));
                            check (sb.dragging, "in Edit it is");
                            sb.dragging = false; sb.dragFrom = sb.dropAt = -1;
                            sb.mouseDown (ev (a, a, true, false));
                            pump (200);
                            check (modal() != nullptr, "and the menu opens");
                            juce::PopupMenu::dismissAllActiveMenus();
                            pump (200);
                            mc->editButton.click();
                        }
                        // the timecode of each song: its own, kept on disk, wherever the song is in the setlist
                        {
                            const auto dirL = pics.getChildFile ("ltc-libreria");
                            dirL.deleteRecursively();
                            Library lib (dirL);
                            juce::StringArray ids;
                            for (int i = 0; i < 25; ++i) { pbc::Song one; one.title = "Canzone " + std::to_string (i); one.lengthSeconds = 300.0; ids.add (lib.addSong (one)); }
                            check (lib.findSong (ids[0])->song.ltcStart == "01:00:00:00" && lib.findSong (ids[1])->song.ltcStart == "02:00:00:00" && lib.findSong (ids[23])->song.ltcStart == "01:30:00:00", "each new song has its timecode");
                            auto changed = lib.findSong (ids[3])->song;
                            changed.ltcStart = "09:08:07:06";
                            lib.updateSong (ids[3], changed);
                            auto copy = changed; // the same song put in twice
                            const auto twin = lib.addSong (copy);
                            check (lib.findSong (twin)->song.ltcStart == "04:00:00:00", "a copy gets another one (the first free)");
                            changed.ltcStart.clear();
                            lib.updateSong (ids[3], changed);
                            check (lib.findSong (ids[3])->song.ltcStart == "09:08:07:06", "it is not lost on the way");
                            const auto set = lib.addSetlist ("Prova");
                            auto* sl = lib.findSetlist (set);
                            sl->songIds = { ids[5], ids[3], ids[0] };
                            lib.saveSetlist (*sl);
                            sl->songIds.move (1, 0);
                            lib.saveSetlist (*sl);
                            // a library of before: no timecode in the files
                            const auto old = dirL.getChildFile ("Canzoni").getChildFile (ids[7] + ".json");
                            auto v = juce::JSON::parse (old);
                            v.getDynamicObject()->removeProperty ("ltcStart");
                            old.replaceWithText (juce::JSON::toString (v));
                            Library again (dirL);
                            again.loadAll();
                            check (again.findSong (ids[3])->song.ltcStart == "09:08:07:06" && again.findSong (ids[0])->song.ltcStart == "01:00:00:00", "the same after a restart and a new order");
                            check (again.findSong (ids[7])->song.ltcStart == "08:00:00:00" && juce::JSON::parse (old)["ltcStart"].toString() == "08:00:00:00", "an old song gets one, and it is saved");
                            dirL.deleteRecursively();
                            showSongWindow (*mc);
                            pump (300);
                            if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("canzone-ltc.png")); modal()->exitModalState (0); }
                            pump (200);
                        }
                        // Key and MIDI, as in Live
                        using MM = MainComponent::MapMode;
                        auto& ctl = mc->controls;
                        ctl.all.clear();
                        const auto wasPick = mc->settings.pickUp;
                        auto cc = [&] (int n, int v, int ch = 1) { mc->mapMidi (juce::MidiMessage::controllerEvent (ch, n, v)); };
                        auto note = [&] (int n) { mc->mapMidi (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100)); mc->mapMidi (juce::MidiMessage::noteOff (1, n)); };
                        const juce::KeyPress keyQ ('q', {}, 'q'), keyL ('l', {}, 'l');
                        mc->keyMapButton.click();
                        check (mc->mapMode == MM::Key && mc->mapOverlay != nullptr && ! mc->setlistPanel.isVisible(), "Key: the commands light up");
                        int faders = 0; bool play = false;
                        for (const auto& t : mc->mapTargets()) { faders += t.fader; play |= t.id == "play" && t.area == mc->playButton.getBounds(); }
                        check (play && faders == 0, "a key can be given to Play, not to a fader");
                        check (! mc->mapOverlay->hitTest (mc->keyMapButton.getBounds().getCentreX(), mc->keyMapButton.getBounds().getCentreY()), "the Key button itself stays free");
                        mc->pickTarget ("t1.mute");
                        mc->keyPressed (keyQ);
                        mc->pickTarget ("t2.mute");
                        mc->keyPressed (keyQ);
                        mc->pickTarget ("timeline");
                        mc->keyPressed (keyL); // L repeats a part, until it is given to something else
                        pump (100);
                        for (int sk : { 0, 3, 4 }) { mc->setSkin (sk); mc->setSize (1440, 860); pump (300); shot (*mc, pics.getChildFile ("mappa-key-" + juce::String (sk) + ".png")); }
                        mc->setSize (1100, 600); pump (200);
                        targets (*mc, "with Key and MIDI, small window");
                        check (mc->mapOverlay->getBounds() == mc->getLocalBounds(), "the light follows the window");
                        mc->setSize (1440, 860);
                        const bool m1 = mc->engine.isStemMuted (0);
                        mc->pickTarget ({});
                        mc->keyPressed (keyQ);
                        check (mc->engine.isStemMuted (0) == m1, "while mapping nothing is done");
                        mc->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                        check (mc->mapMode == MM::Off && mc->setlistPanel.isVisible(), "Esc leaves");
                        const bool m2 = mc->engine.isStemMuted (1), hid = mc->settings.timelineHidden;
                        mc->keyPressed (keyQ); mc->heldKey = 0;
                        check (mc->engine.isStemMuted (0) != m1 && mc->engine.isStemMuted (1) != m2, "one key, two commands");
                        mc->keyPressed (keyQ); mc->heldKey = 0;
                        mc->keyPressed (keyL); mc->heldKey = 0;
                        check (mc->settings.timelineHidden != hid, "a key given by hand wins over the usual one");
                        mc->keyPressed (keyL); mc->heldKey = 0;

                        mc->midiMapButton.click();
                        mc->pickTarget ("t1.gain"); note (36);
                        check (ctl.find ("t1.gain", true) == nullptr, "a note does not learn a fader");
                        cc (7, 100); cc (7, 101);
                        mc->pickTarget ("t2.solo"); note (36);
                        mc->pickTarget ("fade"); cc (64, 127);
                        mc->pickTarget ("master.gain"); cc (8, 3);
                        mc->pickTarget ("pad.cutoff"); cc (9, 3);
                        pump (100);
                        for (int sk : { 0, 3 }) { mc->setSkin (sk); pump (300); shot (*mc, pics.getChildFile ("mappa-midi-" + juce::String (sk) + ".png")); }
                        mc->midiMapButton.click();
                        check (mc->mapMode == MM::Off && ctl.find ("t1.gain", true) != nullptr, "the MIDI button again leaves");
                        mc->settings.pickUp = true;
                        const float before = mc->engine.stemGainDb (0);
                        cc (7, 0); cc (7, 10);
                        check (std::abs (mc->engine.stemGainDb (0) - before) < 0.01f, "a far fader does not make the volume jump");
                        cc (7, 127); cc (7, 0);
                        check (mc->engine.stemGainDb (0) < -59.0f, "it takes over when it passes there");
                        cc (7, 127);
                        check (std::abs (mc->engine.stemGainDb (0) - 6.0f) < 0.05f, "and holds it");
                        cc (7, 30, 2);
                        check (std::abs (mc->engine.stemGainDb (0) - 6.0f) < 0.05f, "another channel is another control");
                        mc->settings.pickUp = false;
                        ctl.find ("t1.gain", true)->hi = ui::Fader::dbToPos (0.0f);
                        cc (7, 127);
                        check (std::abs (mc->engine.stemGainDb (0)) < 0.05f, "the range is kept");
                        const bool solo = mc->engine.isStemSolo (1);
                        note (36);
                        check (mc->engine.isStemSolo (1) != solo, "a note presses a button, its release does not");
                        note (36);
                        const auto saved = ctl.toVar();
                        ControlMap again;
                        again.fromVar (juce::JSON::parse (juce::JSON::toString (saved)));
                        check (again.all.size() == ctl.all.size() && juce::JSON::toString (again.toVar()) == juce::JSON::toString (saved), "the map comes back as it was");
                        Mapping pedal; pedal.midi = pedal.cc = true;
                        auto press = [&] (int v, juce::uint32 ms) { return ControlMap::isPress (pedal, juce::MidiMessage::controllerEvent (1, 64, v), ms); };
                        const bool a1 = press (127, 1000), a2 = press (0, 1100), a3 = press (127, 1200), a4 = press (127, 2000), a5 = press (127, 2050);
                        check (a1 && ! a2 && a3 && a4 && ! a5, "every kind of pedal: one press, one command");
                        ctl.all.clear();
                        mc->settings.pickUp = wasPick;
                        mc->engine.setStemGainDb (0, before);
                        mc->mixer.rebuild();
                        pump (100);
                    }
                    {
                        // the pad's arrow: one click opens, the next one closes (also when its press is eaten by the panel)
                        auto up = [&]
                        {
                            const auto now = juce::Time::getCurrentTime();
                            auto& b = mc->padMoreButton;
                            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), { 8.0f, 8.0f }, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &b, &b, now, { 8.0f, 8.0f }, now, 1, false);
                        };
                        mc->padMoreButton.mouseDown (up()); mc->padMoreButton.mouseUp (up());
                        pump (120); // (JUCE closes it by itself where the window manager is slow to give the focus)
                        check (mc->padCallout != nullptr, "the pad's arrow opens the panel");
                        shot (*mc, pics.getChildFile ("pad-aperto.png"));
                        if (mc->padCallout != nullptr) mc->padCallout->dismiss(); // what the panel does with the press
                        pump (100);
                        mc->padMoreButton.mouseUp (up());
                        pump (300);
                        check (mc->padCallout == nullptr, "a second click closes it");
                    }
                    mc->offerRelink (id, 12);
                    pump (200);
                    check (dynamic_cast<ui::Dialog*> (modal()) != nullptr && static_cast<ui::Dialog*> (modal())->getButton (0)->hasKeyboardFocus (true), "Enter does the main thing");
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("mancano.png")); modal()->exitModalState (0); }
                    pump (100);
                    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Eliminare \"Holy Forever\"?").withMessage ("I file audio restano.").withButton ("Elimina").withButton ("Annulla").withAssociatedComponent (mc), [] (int) {});
                    pump (200);
                    for (int t = 0; t < 20 && ! (dynamic_cast<ui::Dialog*> (modal()) != nullptr && static_cast<ui::Dialog*> (modal())->getButton (1)->hasKeyboardFocus (true)); ++t) pump (100); // (the window manager gives the keyboard when it can)
                    check (dynamic_cast<ui::Dialog*> (modal()) != nullptr && static_cast<ui::Dialog*> (modal())->getButton (1)->hasKeyboardFocus (true), "Enter does not delete");
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("elimina.png")); modal()->exitModalState (0); }
                    pump (100);
                    // loading it once more offers to put it inside
                    { auto l = lib.findSong (id)->song; l.title = "No One Like The Lord"; l.artist = "Bethel Music"; for (const auto& o : lib.songs()) if (! o.song.cover.empty()) l.cover = o.song.cover; const auto t = lib.addSong (l); mc->setlistPanel.libraryTab.onClick(); mc->setlistPanel.refresh(); shot (mc->setlistPanel, pics.getChildFile ("lista.png")); lib.removeSong (t); mc->setlistPanel.refresh(); }
                    auto newer = lib.findSong (id)->song; newer.versions.clear(); newer.activeVersion = -1; newer.key = "G";
                    for (auto& t : newer.tracks) t.file = juce::File (juce::String (t.file)).getParentDirectory().getChildFile ("altra").getChildFile (juce::File (juce::String (t.file)).getFileName()).getFullPathName().toStdString();
                    const auto n0 = lib.songs().size();
                    mc->addNewSong (newer);
                    pump (200);
                    check (modal() != nullptr && lib.songs().size() == n0, "a title already there: it asks first");
                    if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("gia-in-libreria.png")); modal()->exitModalState (0); }
                    pump (100);
                    mc->setlistPanel.setlistTab.onClick();
                    mc->showKeyMenu (id, mc->keyButton.getScreenBounds());
                    pump (300);
                    for (int i = juce::Desktop::getInstance().getNumComponents(); --i >= 0;)
                        if (auto* c = juce::Desktop::getInstance().getComponent (i); c != mc->getTopLevelComponent())
                            shot (*c, pics.getChildFile ("tonalita.png"));
                    juce::PopupMenu::dismissAllActiveMenus();
                    pump (200);
                    mc->selectKeyVersion (-1);
                    shot (*mc, pics.getChildFile ("tono-scaletta.png"));
                    mc->deleteGeneratedVersions();
                    mc->setlistPanel.selectSetlist (beforeAll);
                    lib.removeSetlist (s1); lib.removeSetlist (s2);
                    mc->setlistPanel.selectSetlist (beforeAll);
                }
                mc->mixer.stemStrips[2]->fader.setDb (-6.8f, true);
                mc->setlistPanel.libraryTab.onClick();
                pump (200);
                shot (*mc, pics.getChildFile ("sei.png"));
                pump (1500);
                const auto back = Library::songFromVar (juce::JSON::parse (Library::songToJson (mc->engine.getSong())));
                check (back.tempo.timeSignature().denominator == 8 && std::abs (back.tempo.initialBpm() - bpm) < 0.01, "and it is saved");
            }

            // the voice commands, with a real model and recorded phrases (VOICE = folder with model.bin and *.f32 at 16 kHz)
            check (mc->voice == nullptr, "voice: nothing is opened while it is off");
            if (const char* v = getenv ("VOICE"))
            {
                const juce::File dir (v);
                GuideAnalyzer::defaultModelFile().getParentDirectory().createDirectory();
                dir.getChildFile ("model.bin").copyFileTo (GuideAnalyzer::defaultModelFile());
                mc->settings.voiceOn = mc->settings.voiceSave = true;
                mc->applyVoice();
                auto& in = *mc->voice;
                check (waitFor ([&] { return in.modelLoaded(); }, 20000), "voice: the model is loaded");
                in.devices.removeAudioCallback (&in);
                in.rate = 16000.0;
                in.ring.assign (160000, 0.0f);
                in.setPedal ("cc 64");
                auto say = [&] (const char* file)
                {
                    juce::MemoryBlock m;
                    dir.getChildFile (file).loadFileAsData (m);
                    in.handleIncomingMidiMessage (nullptr, juce::MidiMessage::controllerEvent (1, 64, 127));
                    waitFor ([&] { return in.held(); }, 1000);
                    const float* x = (const float*) m.getData();
                    for (int at = 0, n = (int) m.getSize() / 4; at < n; at += 512)
                    {
                        const float* p = x + at;
                        in.audioDeviceIOCallbackWithContext (&p, 1, nullptr, 0, juce::jmin (512, n - at), {});
                    }
                    mc->voiceBadge.text = {};
                    in.handleIncomingMidiMessage (nullptr, juce::MidiMessage::controllerEvent (1, 64, 0));
                    waitFor ([&] { return ! in.held() && ! in.thinking() && mc->voiceBadge.text != "..." && mc->voiceBadge.text.isNotEmpty(); }, 15000);
                    std::printf ("      %s -> %s\n", file, mc->voiceBadge.text.toRawUTF8());
                };
                mc->engine.locate (0);
                mc->togglePlay();
                say ("c_paola_1.0_Vai-al-coro.f32");
                shot (*mc, pics.getChildFile ("voce.png"));
                const auto target = mc->engine.pendingJumpBlock();
                check (target >= 0 && mc->engine.getSong().sections[(size_t) mc->engine.playBlocks()[(size_t) target].section].part == pbc::Ritornello, "voice: \"vai al coro\" plans the jump");
                say ("o_paola_1.0_Grazie-a-tutti.f32");
                check (mc->engine.isPlaying(), "voice: another sentence does nothing");
                say ("c_paola_1.0_Ferma-tutto.f32");
                check (! mc->engine.isPlaying(), "voice: \"ferma tutto\" stops");
                check (MainComponent::voiceTakesFolder().getNumberOfChildFiles (juce::File::findFiles, "*.wav") == 3, "voice: the takes are kept");
                showSettingsWindow (*mc, SettingsPage::Voice);
                pump (600);
                if (modal() != nullptr) { shot (*modal(), pics.getChildFile ("voce-imp.png")); modal()->exitModalState (0); }
                mc->settings.voiceOn = false;
                mc->applyVoice();
                check (mc->voice == nullptr, "voice: switched off, all closed");
            }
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
                for (int p = 0; p < 8; ++p)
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
