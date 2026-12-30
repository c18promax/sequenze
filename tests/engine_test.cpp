#include <mutex>
// End-to-end test of AudioEngine with a fake audio device (no sound card needed).
// It writes small synthetic stems, plays them through the real callback and checks the output:
// routing, gain, mute, solo, master, click, LTC and the bar-quantised section jump.
#include "AudioEngine.h"
#include "BasePad.h"
#include <thread>
#include "MidiClock.h"
#include "Parts.h"
#include "Transposer.h"
#include "Library.h"
#include "GuideAnalyzer.h"
#include "Peaks.h"
#include <cmath>
#include <cstdio>
#include <juce_events/juce_events.h>

namespace
{
int failures = 0;
#define CHECK(cond) do { if (! (cond)) { ++failures; std::printf ("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)
#define CHECK_NEAR(a, b, eps) do { const double va = (a), vb = (b); if (std::abs (va - vb) > (eps)) { ++failures; \
    std::printf ("FAIL line %d: %s = %.5f, expected %.5f\n", __LINE__, #a, va, vb); } } while (0)

constexpr double sr = 48000.0;
constexpr int blockSize = 512;
constexpr int numOut = 8;

class FakeDevice : public juce::AudioIODevice
{
public:
    FakeDevice() : juce::AudioIODevice ("fake", "fake") { active.setRange (0, numOut, true); }
    juce::StringArray getOutputChannelNames() override { juce::StringArray a; for (int i = 0; i < numOut; ++i) a.add (juce::String (i + 1)); return a; }
    juce::StringArray getInputChannelNames() override { return {}; }
    juce::Array<double> getAvailableSampleRates() override { return { sr }; }
    juce::Array<int> getAvailableBufferSizes() override { return { blockSize }; }
    int getDefaultBufferSize() override { return blockSize; }
    juce::String open (const juce::BigInteger&, const juce::BigInteger&, double, int) override { return {}; }
    void close() override {}
    bool isOpen() override { return true; }
    void start (juce::AudioIODeviceCallback*) override {}
    void stop() override {}
    bool isPlaying() override { return true; }
    juce::String getLastError() override { return {}; }
    int getCurrentBufferSizeSamples() override { return blockSize; }
    double getCurrentSampleRate() override { return sr; }
    int getCurrentBitDepth() override { return 32; }
    juce::BigInteger getActiveOutputChannels() const override { return active; }
    juce::BigInteger getActiveInputChannels() const override { return {}; }
    int getOutputLatencyInSamples() override { return 0; }
    int getInputLatencyInSamples() override { return 0; }
private:
    juce::BigInteger active;
};

// constant-value stereo file; if sectionLevels is given, the value depends on the section (bar / 4)
void writeWav (const juce::File& f, double seconds, std::function<float (double)> valueAt, double rate = sr)
{
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), rate, 2, 24, {}, 0));
    const int total = (int) (seconds * rate);
    juce::AudioBuffer<float> b (2, 4096);
    for (int pos = 0; pos < total; pos += 4096)
    {
        const int n = juce::jmin (4096, total - pos);
        for (int i = 0; i < n; ++i)
        {
            const float v = valueAt ((double) (pos + i) / rate);
            b.setSample (0, i, v);
            b.setSample (1, i, v);
        }
        w->writeFromAudioSampleBuffer (b, 0, n);
    }
}

struct Capture
{
    std::vector<std::vector<float>> ch = std::vector<std::vector<float>> (numOut);
    size_t size() const { return ch[0].size(); }
};

void pump (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); }

// Play, and wait for the disk (on a slow machine the start is not immediate)
void playNow (AudioEngine& e)
{
    e.play();
    for (int i = 0; i < 400 && e.isStarting(); ++i) pump (5);
}

void render (AudioEngine& e, Capture& cap, double seconds)
{
    const int blocks = (int) (seconds * sr / blockSize);
    std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
    float* ptrs[numOut];
    for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();

    for (int b = 0; b < blocks; ++b)
    {
        e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
        for (int i = 0; i < numOut; ++i)
            cap.ch[(size_t) i].insert (cap.ch[(size_t) i].end(), buf[(size_t) i].begin(), buf[(size_t) i].end());
        pump (9); // roughly real time; also runs the engine's jump timer
    }
}

double meanAbs (const std::vector<float>& v, size_t from, size_t to)
{
    double s = 0.0;
    for (size_t i = from; i < to && i < v.size(); ++i) s += std::abs (v[i]);
    return to > from ? s / (double) (to - from) : 0.0;
}

pbc::Song makeSong (const std::vector<juce::File>& files, const std::vector<int>& pairs)
{
    pbc::Song s;
    s.title = "test";
    s.tempo = pbc::TempoMap (120.0); // 1 bar = 2 s
    for (size_t i = 0; i < files.size(); ++i)
    {
        pbc::Track t;
        t.name = "stem" + std::to_string (i);
        t.file = files[i].getFullPathName().toStdString();
        t.outputPair = pairs[i];
        s.tracks.push_back (t);
    }
    for (int i = 0; i < 3; ++i)
    {
        pbc::Section sec;
        sec.startBar = i * 4;
        sec.lengthBars = 4;
        s.sections.push_back (sec);
    }
    pbc::setSectionPart (s, 0, pbc::Intro);
    pbc::setSectionPart (s, 1, pbc::Strofa);
    pbc::setSectionPart (s, 2, pbc::Ritornello);
    return s;
}

// ---- LTC decoding of captured audio (same idea as the unit test in test_main.cpp) ----------
std::vector<pbc::Timecode> decodeLtc (const std::vector<float>& s, pbc::LtcRate rate)
{
    const double T = sr / (pbc::ltcFramesPerSecond (rate) * 80.0);
    std::vector<size_t> cross;
    for (size_t i = 1; i < s.size(); ++i)
        if ((s[i - 1] > 0.0f) != (s[i] > 0.0f)) cross.push_back (i);

    std::vector<uint8_t> bits;
    for (size_t k = 0; k + 1 < cross.size();)
    {
        const double d = (double) cross[k + 1] - (double) cross[k];
        if (d > 0.75 * T) { bits.push_back (0); k += 1; }
        else
        {
            if (k + 2 >= cross.size()) break;
            const double d2 = (double) cross[k + 2] - (double) cross[k + 1];
            if (d2 > 0.75 * T) { k += 1; continue; }
            bits.push_back (1);
            k += 2;
        }
    }

    static const uint8_t sync[16] = { 0,0,1,1, 1,1,1,1, 1,1,1,1, 1,1,0,1 };
    std::vector<pbc::Timecode> out;
    for (size_t idx = 64; idx + 16 <= bits.size();)
    {
        bool match = true;
        for (size_t j = 0; j < 16 && match; ++j) match = (bits[idx + j] == sync[j]);
        if (! match) { ++idx; continue; }
        std::array<uint8_t, 80> frame {};
        for (size_t j = 0; j < 80; ++j) frame[j] = bits[idx - 64 + j];
        out.push_back (pbc::parseLtcFrameBits (frame));
        idx += 80;
    }
    return out;
}
} // namespace

int main()
{
    std::setvbuf (stdout, nullptr, _IONBF, 0); // what was done is seen also if it hangs
    juce::ScopedJuceInitialiser_GUI init;
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("pbc_engine_test");
    dir.deleteRecursively(); // a previous run may have been interrupted
    dir.createDirectory();

    // stems: A = 0.5 constant, B = 0.2 constant, M = marker (0.1 / 0.2 / 0.3 per 4-bar section)
    const auto fileA = dir.getChildFile ("A.wav"), fileB = dir.getChildFile ("B.wav"), fileM = dir.getChildFile ("M.wav");
    writeWav (fileA, 30.0, [] (double) { return 0.5f; });
    writeWav (fileB, 30.0, [] (double) { return 0.2f; });
    writeWav (fileM, 30.0, [] (double t) { return t < 8.0 ? 0.1f : (t < 16.0 ? 0.2f : 0.3f); });

    juce::AudioDeviceManager dm; // no device opened: the engine is driven by hand
    FakeDevice device;

// ---- 0. the disk: every sample in its place, copies identical, songs that play with the disk unplugged ----
    {
        const auto away = dir.getChildFile ("hdd").getChildFile ("Canzone"); // (a path with /hdd/ counts as another disk)
        away.createDirectory();
        // a file where the value says the position (24 bit: 8 million steps)
        const auto ramp = away.getChildFile ("Rampa.wav");
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (ramp), sr, 2, 24, {}, 0));
            const int total = (int) sr * 60;
            juce::AudioBuffer<float> b (2, 4096);
            for (int p = 0; p < total; p += 4096)
            {
                const int n = juce::jmin (4096, total - p);
                for (int i = 0; i < n; ++i) { b.setSample (0, i, (float) (p + i) / 8388608.0f); b.setSample (1, i, -(float) (p + i) / 8388608.0f); }
                w->writeFromAudioSampleBuffer (b, 0, n);
            }
        }
        auto wrongAt = [&] (const juce::AudioBuffer<float>& b, juce::int64 p, int n, bool silenceAllowed)
        {
            int wrong = 0;
            for (int i = 0; i < n; ++i)
            {
                const float v = b.getSample (0, i), want = p + i < (juce::int64) sr * 60 ? (float) (p + i) / 8388608.0f : 0.0f;
                if (std::abs (v - want) > 1.0e-7f && ! (silenceAllowed && v == 0.0f)) ++wrong;
                if (std::abs (v + b.getSample (1, i)) > 1.0e-7f) ++wrong;
            }
            return wrong;
        };
        {
            // reads and jumps at random while another thread asks for new positions
            auto file = disk::AudioFile::open (ramp);
            CHECK (file != nullptr && disk::AudioFile::open (ramp) == file); // opened once
            disk::DiskStream st (file, 2);
            st.prepare (sr, 2.0);
            juce::Random rnd (7);
            juce::AudioBuffer<float> b (2, 1024);
            int wrong = 0, late = 0, blocks = 0;
            for (int j = 0; j < 60; ++j)
            {
                const auto at = (juce::int64) (rnd.nextFloat() * (float) sr * 61.0f);
                st.seek (at);
                st.setUse (disk::DiskStream::wanted);
                for (int t = 0; t < 400 && ! st.ready (20000); ++t) juce::Thread::sleep (1);
                CHECK (st.ready (20000));
                st.setUse (disk::DiskStream::sounding);
                const int before = disk::DiskStream::missed.load();
                for (int k = 0; k < 300; ++k)
                {
                    const int n = 1 + rnd.nextInt (1024);
                    const auto p = st.position();
                    st.read (b, n);
                    wrong += wrongAt (b, p, n, true);
                    ++blocks;
                    if (k % 4 == 0) juce::Thread::sleep (1);
                }
                late += disk::DiskStream::missed.load() - before;
                if (j % 5 == 0) { st.setUse (disk::DiskStream::parked); juce::Thread::sleep (3); st.read (b, 512); }
            }
            CHECK (wrong == 0);
            std::printf ("disk: %d blocks at random places, %d wrong samples, %d late\n", blocks, wrong, late);
            // moved under the reader's feet
            std::atomic<bool> stop { false };
            std::thread mover ([&] { juce::Random r2 (3); while (! stop) { st.seek ((juce::int64) (r2.nextFloat() * (float) sr * 58.0f)); st.setUse (r2.nextInt (10) == 0 ? disk::DiskStream::parked : disk::DiskStream::sounding); std::this_thread::sleep_for (std::chrono::microseconds (r2.nextInt (3000))); } });
            int torn = 0;
            for (int k = 0; k < 20000; ++k)
            {
                st.read (b, 256);
                // whatever it gives must be one stretch of the file, or silence
                int start = 0;
                while (start < 256 && b.getSample (0, start) == 0.0f) ++start;
                for (int i = start + 1; i < 256; ++i)
                    if (b.getSample (0, i) != 0.0f && std::abs (b.getSample (0, i) - b.getSample (0, i - 1) - 1.0f / 8388608.0f) > 1.0e-7f) { ++torn; break; }
                if (k % 8 == 0) std::this_thread::sleep_for (std::chrono::microseconds (200));
            }
            stop = true;
            mover.join();
            CHECK (torn == 0);
        }
        // copies
        auto& copies = disk::Copies::get();
        const auto here = dir.getChildFile ("Copie");
        copies.open (here);
       #if JUCE_LINUX
        CHECK (disk::isExternal (ramp) && ! disk::isExternal (fileA));
       #endif
        CHECK (copies.readable (ramp) == ramp);
        const auto small = away.getChildFile ("Piccola.wav");
        writeWav (small, 12.0, [] (double t) { return t < 6.0 ? 0.3f : 0.1f; }, 44100.0);
        copies.want ({ ramp, small, away.getChildFile ("Non c'e'.wav") });
        for (int t = 0; t < 400 && copies.state().done < 2; ++t) pump (25);
        CHECK (copies.state().done == 2);
        const auto copy = copies.readable (ramp);
        CHECK (copy != ramp && copy.hasFileExtension ("flac") && copy.getSize() < ramp.getSize());
        {
            auto a = disk::openReader (ramp);
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> o (wav.createReaderFor (ramp.createInputStream().release(), true));
            CHECK (a != nullptr && o != nullptr && a->lengthInSamples == o->lengthInSamples && a->sampleRate == o->sampleRate);
            juce::AudioBuffer<float> x (2, 65536), y (2, 65536);
            int different = 0;
            for (juce::int64 p = 0; p + 65536 < o->lengthInSamples; p += 65536 * 3)
            {
                a->read (&x, 0, 65536, p, true, true);
                o->read (&y, 0, 65536, p, true, true);
                for (int i = 0; i < 65536; ++i) different += x.getSample (0, i) != y.getSample (0, i) || x.getSample (1, i) != y.getSample (1, i);
            }
            CHECK (different == 0);
        }
        // the disk is unplugged
        auto song = makeSong ({ small }, { 0 });
        CHECK (away.getParentDirectory().moveFileTo (dir.getChildFile ("staccato")));
        CHECK (! small.existsAsFile() && copies.available (small));
        {
            AudioEngine e (dm);
            const auto r = e.loadSong (song, dir);
            CHECK (r.ok && r.missing == 0);
            e.audioDeviceAboutToStart (&device);
            pump (200);
            e.setMasterGainDb (0.0f);
            playNow (e);
            Capture c;
            render (e, c, 0.5);
            CHECK_NEAR (meanAbs (c.ch[0], 4000, 20000), 0.3, 0.01);
        }
        // back, and changed: the original again
        CHECK (dir.getChildFile ("staccato").moveFileTo (away.getParentDirectory()));
        writeWav (small, 9.0, [] (double) { return 0.45f; });
        CHECK (copies.readable (small) == small);
        // from one day to the next
        copies.open (here);
        CHECK (copies.readable (ramp) == copy);
        copies.clear();
        CHECK (copies.readable (ramp) == ramp && ! copy.existsAsFile());
        // no room: nothing is copied, nothing breaks
        const auto keep = copies.keepFree;
        copies.keepFree = std::numeric_limits<juce::int64>::max() / 2;
        copies.want ({ ramp });
        pump (400);
        CHECK (copies.state().done == 0 && copies.state().full);
        copies.keepFree = keep;
        copies.want ({});
    }

    // the pad that comes with the app: the key it says, no seam, the same level in every key
    for (int k = 0; k < 12; k += 5)
    {
        std::vector<float> l, r;
        CHECK (pbc::renderBasePad (k, sr, l, r) && l.size() == r.size() && l.size() > (size_t) (sr * 30.0));
        double sum = 0.0, step = 0.0;
        for (size_t i = 0; i < l.size(); ++i) { sum += (double) l[i] * l[i]; if (i > 0) step = std::max (step, (double) std::abs (l[i] - l[i - 1])); }
        CHECK_NEAR (std::sqrt (sum / (double) l.size()), 0.158, 0.04);
        CHECK (std::abs (l.front() - l.back()) <= step);
        auto level = [&] (double f) { double re = 0, im = 0; for (size_t i = 0; i < l.size(); ++i) { re += l[i] * std::cos (2 * juce::MathConstants<double>::pi * f * (double) i / sr); im += l[i] * std::sin (2 * juce::MathConstants<double>::pi * f * (double) i / sr); } return std::hypot (re, im); };
        const double root = 440.0 * std::pow (2.0, (48 + k - 69) / 12.0);
        CHECK (level (std::round (root * (double) l.size() / sr) * sr / (double) l.size()) > 20.0 * level (std::round (root * std::pow (2.0, 1.0 / 12.0) * (double) l.size() / sr) * sr / (double) l.size()));
    }

        // ---- 1. mixer ---------------------------------------------------------------------------------
    {
        AudioEngine e (dm);
        const auto r = e.loadSong (makeSong ({ fileA, fileB }, { 0, 1 }), dir);
        CHECK (r.ok);
        e.audioDeviceAboutToStart (&device);
        pump (700); // let the readers fill their buffers
        e.setMasterGainDb (0.0f);
        playNow (e);

        Capture c;
        render (e, c, 0.5);
        CHECK_NEAR (meanAbs (c.ch[0], 4000, 20000), 0.5, 0.01);  // A on outputs 1-2
        CHECK_NEAR (meanAbs (c.ch[1], 4000, 20000), 0.5, 0.01);
        CHECK_NEAR (meanAbs (c.ch[2], 4000, 20000), 0.2, 0.01);  // B on outputs 3-4
        CHECK_NEAR (meanAbs (c.ch[3], 4000, 20000), 0.2, 0.01);
        CHECK_NEAR (meanAbs (c.ch[4], 4000, 20000), 0.0, 0.001);

        // gain -6 dB on B
        e.setStemGainDb (1, -6.0f);
        Capture c2;
        render (e, c2, 0.3);
        CHECK_NEAR (meanAbs (c2.ch[2], 8000, 14000), 0.2 * std::pow (10.0, -6.0 / 20.0), 0.005);

        // mute A
        e.setStemMute (0, true);
        Capture c3;
        render (e, c3, 0.3);
        CHECK_NEAR (meanAbs (c3.ch[0], 8000, 14000), 0.0, 0.001);
        CHECK (! e.isStemAudible (0) && e.isStemAudible (1));

        // solo A while muted -> still muted; unmute + solo A silences B
        e.setStemMute (0, false);
        e.setStemSolo (0, true);
        Capture c4;
        render (e, c4, 0.3);
        CHECK_NEAR (meanAbs (c4.ch[0], 8000, 14000), 0.5, 0.01);
        CHECK_NEAR (meanAbs (c4.ch[2], 8000, 14000), 0.0, 0.001);
        e.setStemSolo (0, false);

        // master -6 dB scales everything
        e.setMasterGainDb (-6.0f);
        Capture c5;
        render (e, c5, 0.3);
        CHECK_NEAR (meanAbs (c5.ch[0], 8000, 14000), 0.5 * std::pow (10.0, -6.0 / 20.0), 0.01);

        // meters saw something
        CHECK (e.takeStemPeak (0) > 0.3f);
        CHECK (e.takeMasterPeak() > 0.1f);

        // pause keeps the position, stop rewinds
        e.pause();
        const double pausedAt = e.positionSeconds();
        CHECK (pausedAt > 1.0);
        Capture c6;
        render (e, c6, 0.2);
        CHECK_NEAR (meanAbs (c6.ch[0], 0, c6.size()), 0.0, 0.0001);
        CHECK_NEAR (e.positionSeconds(), pausedAt, 0.0001);
        e.stop();
        CHECK_NEAR (e.positionSeconds(), 0.0, 0.0001);
        e.audioDeviceStopped();
    }

    // ---- 2. click (mono, one output) and LTC on their own outputs -------------------------------------
    {
        AudioEngine e (dm);
        e.loadSong (makeSong ({ fileA }, { 0 }), dir);
        e.audioDeviceAboutToStart (&device);
        pump (500);
        e.setClickLevels (1.0f, 0.7f, 0.0f, 0.0f);
        e.setClickChannel (5);      // output 6 only
        e.setClickEnabled (true);
        e.setLtc (7, pbc::LtcRate::Fps25, 0.5f); // output 8
        playNow (e);

        Capture c;
        render (e, c, 2.2);
        double clickPeak = 0.0, otherClick = 0.0;
        for (float v : c.ch[5]) clickPeak = std::max (clickPeak, (double) std::abs (v));
        for (int ch : { 2, 3, 4 })
            for (float v : c.ch[(size_t) ch]) otherClick = std::max (otherClick, (double) std::abs (v));
        CHECK (clickPeak > 0.4);            // clicks on output 6
        CHECK (otherClick < 1.0e-6);        // and nowhere else: mono, single output
        CHECK_NEAR (meanAbs (c.ch[6], 0, c.size()), 0.0, 1.0e-6);

        const auto frames = decodeLtc (c.ch[7], pbc::LtcRate::Fps25);
        CHECK (frames.size() > 40);
        for (size_t i = 1; i < frames.size(); ++i)
            CHECK (pbc::timecodeToFrames (frames[i], pbc::LtcRate::Fps25) == pbc::timecodeToFrames (frames[i - 1], pbc::LtcRate::Fps25) + 1);

        // click gain / disable
        e.setClickEnabled (false);
        Capture c2;
        render (e, c2, 0.5);
        double after = 0.0;
        for (float v : c2.ch[5]) after = std::max (after, (double) std::abs (v));
        CHECK (after < 1.0e-6);
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 3. section jump: quantised to the bar line, LTC follows --------------------------------------
    {
        AudioEngine e (dm);
        e.loadSong (makeSong ({ fileM }, { 0 }), dir);
        e.audioDeviceAboutToStart (&device);
        pump (700);
        e.setLtc (7, pbc::LtcRate::Fps25, 0.5f);
        playNow (e);

        Capture c;
        render (e, c, 2.5);               // now at ~2.5 s: inside bar 2 of section 0 (value 0.1)
        CHECK_NEAR (meanAbs (c.ch[0], 20000, 100000), 0.1, 0.005);
        const auto before = c.size();

        e.requestJump (2);                // -> section 2 (value 0.3), starts at bar 8 = 16 s
        CHECK (e.pendingJumpSection() == 2);
        render (e, c, 3.2);               // run past the next bar line (4.0 s)

        // find the first sample that carries the new section value
        size_t switchAt = 0;
        for (size_t i = before; i < c.size(); ++i)
            if (std::abs (c.ch[0][i] - 0.3f) < 0.002f) { switchAt = i; break; }
        CHECK (switchAt > 0);
        const double switchSec = (double) switchAt / sr;
        std::printf ("jump became audible at %.4f s (bar line at 4.0000 s)\n", switchSec);
        CHECK (switchSec >= 3.99 && switchSec <= 4.01);       // lands on the bar line (cross-fade <= 128 samples)

        // before the line: old section; after it: new section, no pops (smooth values only)
        CHECK_NEAR (meanAbs (c.ch[0], (size_t) (3.5 * sr), (size_t) (3.95 * sr)), 0.1, 0.005);
        CHECK_NEAR (meanAbs (c.ch[0], (size_t) (4.2 * sr), (size_t) (5.5 * sr)), 0.3, 0.005);
        float maxStep = 0.0f;
        for (size_t i = before + 1; i < c.size(); ++i)
            maxStep = std::max (maxStep, std::abs (c.ch[0][i] - c.ch[0][i - 1]));
        CHECK (maxStep < 0.01f);

        // the song position jumped too: 16 s + (time since the bar line)
        CHECK_NEAR (e.positionSeconds(), 16.0 + (c.size() / sr - 4.0), 0.05);
        CHECK (e.currentSectionIndex() == 2);
        CHECK (e.pendingJumpSection() == -1);

        // LTC: before the jump it follows the timeline, after it restarts from the new position
        const auto frames = decodeLtc (c.ch[7], pbc::LtcRate::Fps25);
        CHECK (frames.size() > 100);
        bool sawJump = false;
        for (size_t i = 1; i < frames.size(); ++i)
        {
            const auto a = pbc::timecodeToFrames (frames[i - 1], pbc::LtcRate::Fps25);
            const auto b = pbc::timecodeToFrames (frames[i], pbc::LtcRate::Fps25);
            if (b != a + 1)
            {
                sawJump = true;
                CHECK_NEAR ((double) a / 25.0, 4.0, 0.1);      // last frame before: ~4 s of timeline
                CHECK_NEAR ((double) b / 25.0, 16.0, 0.1);     // first frame after: 16 s (start of section 3)
            }
        }
        CHECK (sawJump);
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 3b. LTC = start of the song + place in its files: jump, repeat, arrangement, rate and start changed meanwhile ----
    {
        auto song = makeSong ({ dir.getChildFile ("Blocks.wav") }, { 0 });
        writeWav (dir.getChildFile ("Blocks.wav"), 16.0, [] (double t) { return 0.1f * (float) (1 + (int) (t / 4.0)); });
        song.ltcStart = "05:30:00:10";
        song.sections.clear();
        for (int i = 0; i < 4; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }
        song.ensureSectionIds();
        song.newArrangementFromCurrent ("A D B");
        auto& bl = song.arrangements.back().blocks;
        bl = { bl[0], bl[3], bl[1], bl[2] };
        AudioEngine e (dm);
        e.setLtc (7, pbc::LtcRate::Fps25, 0.5f);
        CHECK (e.loadSong (song, dir).ok);
        e.audioDeviceAboutToStart (&device);
        pump (500);
        e.toggleBlockLoop (1); // A D D B, then C by hand
        playNow (e);
        std::vector<float> code;
        std::vector<int64_t> where; // position of the song at the start of every buffer
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        auto run = [&] (double seconds)
        {
            for (int b = 0; b < (int) (seconds * sr / blockSize); ++b)
            {
                where.push_back ((int64_t) std::llround (e.positionSeconds() * sr));
                e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
                code.insert (code.end(), buf[7].begin(), buf[7].end());
                e.housekeeping();
                pump (6);
            }
        };
        auto check = [&] (pbc::LtcRate rate, const char* start, const char* what)
        {
            pbc::Timecode tc;
            pbc::parseTimecode (start, tc);
            const double fps = pbc::ltcFramesPerSecond (rate);
            // buffer by buffer, away from the jumps: half a second is decoded and compared with the place in the song
            int compared = 0, wrong = 0;
            const int n = (int) (0.5 * sr / blockSize);
            for (int b = 0; b + n < (int) where.size(); b += n / 2)
            {
                if (where[(size_t) (b + n)] - where[(size_t) b] != (int64_t) n * blockSize) continue;
                const std::vector<float> piece (code.begin() + b * blockSize, code.begin() + (b + n) * blockSize);
                const auto frames = decodeLtc (piece, rate);
                if (frames.empty()) { ++wrong; continue; }
                const double first = (double) pbc::startFrames (tc, rate) + (double) where[(size_t) b] / sr * fps;
                const double got = (double) pbc::timecodeToFrames (frames.front(), rate);
                ++compared;
                if (got < first - 0.05 || got > first + 2.05) { ++wrong; std::printf ("LTC %s: %.2f, want %.2f\n", what, got, first); }
            }
            std::printf ("LTC %s: %d places compared, %d wrong\n", what, compared, wrong);
            CHECK (compared > 5 && wrong == 0);
            code.clear(); where.clear();
        };
        run (14.0);
        CHECK (e.currentBlock() == 2);
        e.requestBlockJump (3);
        run (4.0);
        CHECK (e.currentBlock() == 3);
        check (pbc::LtcRate::Fps25, "05:30:00:10", "with a repeat, an arrangement and a jump");
        e.stop();
        pump (300);
        playNow (e);
        run (0.5);
        code.clear(); where.clear();
        e.setLtc (7, pbc::LtcRate::Fps2997Drop, 0.5f);
        run (4.0);
        check (pbc::LtcRate::Fps2997Drop, "05:30:00:10", "rate changed while playing");
        e.songForEditing().ltcStart = "07:00:00:00";
        e.housekeeping();
        run (4.0);
        check (pbc::LtcRate::Fps2997Drop, "07:00:00:00", "start changed while playing");
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 4. fade out --------------------------------------------------------------------------------------
    {
        AudioEngine e (dm);
        e.loadSong (makeSong ({ fileA }, { 0 }), dir);
        e.audioDeviceAboutToStart (&device);
        pump (500);
        playNow (e);
        Capture c;
        render (e, c, 0.3);
        e.fadeOutAndStop (1.0);
        render (e, c, 1.4);
        CHECK_NEAR (meanAbs (c.ch[0], (size_t) (0.3 * sr), (size_t) (0.35 * sr)), 0.5, 0.03);      // just after the request
        CHECK_NEAR (meanAbs (c.ch[0], (size_t) (0.3 * sr + 0.5 * sr), (size_t) (0.3 * sr + 0.55 * sr)), 0.25, 0.06); // half way
        CHECK_NEAR (meanAbs (c.ch[0], (size_t) (1.45 * sr), c.size()), 0.0, 0.001);                // silent at the end
        e.housekeeping();
        CHECK (! e.isPlaying());
        CHECK_NEAR (e.positionSeconds(), 0.0, 0.0001);
        e.audioDeviceStopped();
    }

    // ---- 5. files at other sample rates / MP3 are converted automatically (device at 48 kHz) ---------------
    {
        const auto f441 = dir.getChildFile ("M441.wav"), f96 = dir.getChildFile ("M96.wav"), fMp3 = dir.getChildFile ("sine.mp3");
        auto marker = [] (double t) { return t < 8.0 ? 0.1f : (t < 16.0 ? 0.2f : 0.3f); };
        writeWav (f441, 30.0, marker, 44100.0);
        writeWav (f96, 30.0, marker, 96000.0);
        const auto wavSine = dir.getChildFile ("sine.wav");
        writeWav (wavSine, 6.0, [] (double t) { return (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 1000.0 * t)); }, 44100.0);
        const int rc = std::system (("ffmpeg -loglevel error -y -i \"" + wavSine.getFullPathName().toStdString() + "\" -b:a 192k \"" + fMp3.getFullPathName().toStdString() + "\"").c_str());
        CHECK (rc == 0 && fMp3.existsAsFile());

        for (const auto& file : { f441, f96 })
        {
            AudioEngine e (dm);
            const auto r = e.loadSong (makeSong ({ file }, { 0 }), dir);
            CHECK (r.ok);
            e.audioDeviceAboutToStart (&device);
            pump (700);
            e.locate ((int64_t) (7.0 * sr)); // 1 s before the 8 s marker change
            playNow (e);
            Capture c;
            render (e, c, 2.0);
            CHECK_NEAR (meanAbs (c.ch[0], (size_t) (0.2 * sr), (size_t) (0.9 * sr)), 0.1, 0.002);
            CHECK_NEAR (meanAbs (c.ch[0], (size_t) (1.1 * sr), (size_t) (1.9 * sr)), 0.2, 0.002);
            size_t at = 0;
            for (size_t i = 0; i < c.size(); ++i)
                if (c.ch[0][i] > 0.15f) { at = i; break; }
            std::printf ("%s: marker change at %.4f s (expected 1.0000)\n", file.getFileName().toRawUTF8(), (double) at / sr);
            CHECK_NEAR ((double) at / sr, 1.0, 0.002);
            e.stop();
            e.audioDeviceStopped();
        }

        {
            AudioEngine e (dm);
            const auto r = e.loadSong (makeSong ({ fMp3 }, { 0 }), dir);
            CHECK (r.ok);
            e.audioDeviceAboutToStart (&device);
            pump (700);
            playNow (e);
            Capture c;
            render (e, c, 2.0);
            double sq = 0.0;
            const size_t a = (size_t) (0.5 * sr), b = (size_t) (1.9 * sr);
            for (size_t i = a; i < b; ++i) sq += (double) c.ch[0][i] * c.ch[0][i];
            const double rms = std::sqrt (sq / (double) (b - a));
            std::printf ("mp3 1 kHz sine: rms %.4f (expected 0.3536)\n", rms);
            CHECK_NEAR (rms, 0.3536, 0.015);
            e.stop();
            e.audioDeviceStopped();
        }
    }

    // ---- 6. LUFS leveller: click / guide stems brought to the target, music stems untouched ----------------
    {
        const auto fClick = dir.getChildFile ("Click.wav"), fBass = dir.getChildFile ("Bass.wav");
        const double amp = std::pow (10.0, -30.0 / 20.0); // stereo 1 kHz at -30 dBFS = -30 LUFS
        auto sine = [amp] (double t) { return (float) (amp * std::sin (2.0 * 3.14159265358979 * 1000.0 * t)); };
        writeWav (fClick, 10.0, sine);
        writeWav (fBass, 10.0, sine);

        auto song = makeSong ({ fClick, fBass }, { 0, 1 });
        song.tracks[0].name = "Click";
        song.tracks[1].name = "Bass";
        for (auto& t : song.tracks) t.role = (int) pbc::guessTrackRole (t.name);
        CHECK (song.tracks[0].role == (int) pbc::TrackRole::Click && song.tracks[1].role == (int) pbc::TrackRole::Music);

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.setLeveller (true, -18.0f, -1.0f);
        CHECK (e.stemLevellerPending (0) && ! e.stemLevellerPending (1));

        // the import analysis (same meter the app uses) reports the click loudness
        {
            juce::AudioFormatManager fm; fm.registerBasicFormats();
            std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (fClick));
            juce::AudioBuffer<float> b (2, (int) r->lengthInSamples);
            r->read (&b, 0, b.getNumSamples(), 0, true, true);
            pbc::LoudnessMeter m (r->sampleRate, 2);
            m.process (b.getArrayOfReadPointers(), b.getNumSamples());
            std::printf ("click measured %.2f LUFS, %.2f dBTP\n", m.integratedLufs(), m.truePeakDb());
            CHECK_NEAR (m.integratedLufs(), -30.0, 0.1);
            e.setTrackLoudness (0, (float) m.integratedLufs(), (float) m.truePeakDb());
        }
        CHECK_NEAR (e.stemLevellerDb (0), 12.0, 0.15);
        CHECK_NEAR (e.stemLevellerDb (1), 0.0, 1e-6);

        e.audioDeviceAboutToStart (&device);
        pump (500);
        playNow (e);
        Capture c;
        render (e, c, 1.0);
        auto rms = [&] (int ch) { double q = 0; size_t a = (size_t) (0.3 * sr), b = c.size(); for (size_t i = a; i < b; ++i) q += (double) c.ch[(size_t) ch][i] * c.ch[(size_t) ch][i]; return std::sqrt (q / (double) (b - a)); };
        const double clickDb = 20.0 * std::log10 (rms (0) / (amp / std::sqrt (2.0)));
        const double bassDb = 20.0 * std::log10 (rms (2) / (amp / std::sqrt (2.0)));
        std::printf ("leveller: click +%.2f dB, bass %+.2f dB\n", clickDb, bassDb);
        CHECK_NEAR (clickDb, 12.0, 0.2);
        CHECK_NEAR (bassDb, 0.0, 0.1);

        e.setLeveller (false, -18.0f, -1.0f); // switch off -> back to the file level
        Capture c2;
        render (e, c2, 0.6);
        double q = 0; for (size_t i = (size_t) (0.2 * sr); i < c2.size(); ++i) q += (double) c2.ch[0][i] * c2.ch[0][i];
        CHECK_NEAR (20.0 * std::log10 (std::sqrt (q / (double) (c2.size() - (size_t) (0.2 * sr))) / (amp / std::sqrt (2.0))), 0.0, 0.2);
        e.stop();
        e.audioDeviceStopped();
    }

   #if PBC_FREE_PITCH
    // ---- 6b. Sequenze Libera: its own copy of the library, the other one is only read ---------------------
    {
        const auto from = dir.getChildFile ("LibOrig"), to = dir.getChildFile ("LibNostra");
        from.deleteRecursively(); to.deleteRecursively();
        Library a (from);
        a.loadAll();
        pbc::Song s; s.title = "Prova"; s.key = "D";
        pbc::Track t; t.name = "Keys"; t.file = "/x/Keys.wav"; s.tracks.push_back (t);
        const auto made = from.getChildFile ("fatta"); made.createDirectory();
        pbc::KeyVersion ready; ready.key = "E"; ready.semitones = 2; ready.generated = true; ready.cacheFolder = made.getFullPathName().toStdString(); ready.files = { "/x/E.flac" };
        pbc::KeyVersion own; own.key = "C"; own.files = { "/x/C.wav" };
        s.versions = { ready, own }; s.activeVersion = 1;
        const auto id = a.addSong (s);
        const auto list = a.addSetlist ("Domenica");
        a.findSetlist (list)->songIds.add (id); a.saveSetlist (*a.findSetlist (list));
        a.setKeyIn (list, id, "t+2");
        juce::String before, after;
        auto all = [&] (juce::String& into) { for (const auto& f : from.findChildFiles (juce::File::findFiles, true)) into << f.getFullPathName() << f.loadFileAsString(); };
        all (before);
        CHECK (Library::copyFrom (from, to));
        CHECK (! Library::copyFrom (from, to)); // only once
        all (after);
        CHECK (before == after);
        Library b (to);
        b.loadAll();
        const auto* c = b.findSong (id);
        CHECK (c != nullptr && c->song.versions.size() == 1 && c->song.versions[0].key == "C" && c->song.activeVersion == 0);
        const auto* sl = b.findSetlist (list);
        CHECK (sl != nullptr && sl->songIds.contains (id) && sl->keyOf (id) == "t+2");
    }
   #endif

    // ---- 7. prepared transposition: pitch moves, timing and length don't --------------------------------
    {
        const auto fIn = dir.getChildFile ("Keys.wav"), fOut = dir.getChildFile ("Keys_up2.flac");
        // 1 s of silence, then 440 Hz until 6 s, then silence again until 8 s
        writeWav (fIn, 8.0, [] (double t) { return (t >= 1.0 && t < 6.0) ? (float) (0.4 * std::sin (2.0 * 3.14159265358979 * 440.0 * t)) : 0.0f; });

        juce::String err;
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        const bool ok = Transposer::transposeFile (fIn, fOut, 2, false, [] (float) { return true; }, err);
        std::printf ("transpose 8 s stereo: %.2f s of CPU\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0);
        CHECK (ok);

        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> a (fm.createReaderFor (fIn)), b (fm.createReaderFor (fOut));
        CHECK (b != nullptr);
        if (b != nullptr)
        {
            CHECK (b->lengthInSamples == a->lengthInSamples);
            juce::AudioBuffer<float> buf (2, (int) b->lengthInSamples);
            b->read (&buf, 0, buf.getNumSamples(), 0, true, true);
            const float* x = buf.getReadPointer (0);

            // frequency by zero crossings between 2 s and 5 s
            int crossings = 0;
            for (int i = (int) (2.0 * sr) + 1; i < (int) (5.0 * sr); ++i)
                if ((x[i - 1] <= 0.0f) != (x[i] <= 0.0f)) ++crossings;
            const double freq = crossings / 2.0 / 3.0;
            std::printf ("transposed tone %.2f Hz (expected %.2f)\n", freq, 440.0 * std::pow (2.0, 2.0 / 12.0));
            CHECK_NEAR (freq, 493.88, 1.0);

            // onset still at 1.0 s
            int onset = 0;
            for (int i = 0; i < buf.getNumSamples(); ++i) if (std::abs (x[i]) > 0.1f) { onset = i; break; }
            std::printf ("onset at %.4f s (expected 1.0000)\n", onset / sr);
            CHECK_NEAR (onset / sr, 1.0, 0.015);

            // level preserved (within 1 dB)
            double q = 0; for (int i = (int) (2.0 * sr); i < (int) (5.0 * sr); ++i) q += (double) x[i] * x[i];
            CHECK_NEAR (20.0 * std::log10 (std::sqrt (q / (3.0 * sr)) / (0.4 / std::sqrt (2.0))), 0.0, 1.0);
        }
    }

    // ---- 8. library: songs and setlists survive a restart ------------------------------------------------
    {
        const auto root = dir.getChildFile ("Lib");
        juce::String idA, idB, setId;
        {
            Library lib (root);
            lib.loadAll();
            pbc::Song a;
            a.title = "Grande e' il Signore";
            a.key = "D";
            a.lengthSeconds = 245.5;
            a.analysed = true;
            a.tempo = pbc::TempoMap (72.0, { 4, 4 }, 3.27);
            a.tempo.addTempoChange (64.0, 76.0);
            pbc::Track t; t.name = "Click"; t.file = "/x/Click.wav"; t.role = 1; t.gainDb = -3.5f; t.outputPair = 2; t.measuredLufs = -26.0f;
            a.tracks.push_back (t);
            pbc::Section sc; sc.startBar = -1; sc.lengthBars = 1; a.sections.push_back (sc);
            sc.startBar = 0; sc.lengthBars = 8; a.sections.push_back (sc);
            pbc::setSectionPart (a, 0, pbc::CountIn);
            pbc::setSectionPart (a, 1, pbc::Intro);
            pbc::KeyVersion kv; kv.key = "E"; kv.files = { "/x/Click_E.wav" }; a.versions.push_back (kv); a.activeVersion = 0;
            idA = lib.addSong (a);
            pbc::Song b; b.title = "Canzone vuota"; b.tempo = pbc::TempoMap (100.0);
            idB = lib.addSong (b);
            setId = lib.addSetlist ("Domenica");
            lib.findSetlist (setId)->songIds = { idB, idA };
            lib.saveSetlist (*lib.findSetlist (setId));
            CHECK (! lib.updateSong (idA, a)); // nothing changed: no write
            a.title = "Grande e' il Signore (live)";
            CHECK (lib.updateSong (idA, a));
        }
        Library lib (root);
        lib.loadAll();
        CHECK (lib.songs().size() == 2 && lib.setlists().size() == 1);
        const auto* a = lib.findSong (idA);
        CHECK (a != nullptr);
        if (a != nullptr)
        {
            const auto& s2 = a->song;
            CHECK (s2.title == "Grande e' il Signore (live)" && s2.key == "D" && std::abs (s2.lengthSeconds - 245.5) < 1e-9);
            CHECK (std::abs (s2.tempo.initialBpm() - 72.0) < 1e-9 && std::abs (s2.tempo.firstBarSeconds() - 3.27) < 1e-9);
            CHECK (s2.tempo.tempoChanges().size() == 1 && std::abs (s2.tempo.tempoChanges()[0].bpm - 76.0) < 1e-9);
            CHECK (s2.tracks.size() == 1 && s2.tracks[0].gainDb == -3.5f && s2.tracks[0].outputPair == 2 && s2.tracks[0].role == 1);
            CHECK (s2.sections.size() == 2 && s2.sections[0].name == "Count-in" && s2.sections[1].startBar == 0 && s2.sections[1].name == "Intro");
            CHECK (s2.versions.size() == 1 && s2.activeVersion == 0 && s2.fileForTrack (0) == "/x/Click_E.wav");
            CHECK (Library::songToJson (s2) == Library::songToJson (Library::songFromVar (Library::songToVar (s2))));
        }
        CHECK ((lib.setlists()[0].name == "Domenica" && lib.setlists()[0].songIds == juce::StringArray (idB, idA)));
        lib.removeSong (idB);
        Library lib2 (root);
        lib2.loadAll();
        CHECK ((lib2.songs().size() == 1 && lib2.setlists()[0].songIds == juce::StringArray (idA)));
    }

    // ---- 9. analysis thread: grid from a click WAV ---------------------------------------------------------
    {
        const auto fClick = dir.getChildFile ("ClickTrack.wav");
        // 2 bars of count-in at 76 BPM 4/4, bar 1 of the click at 1.5 s; accent = higher, louder
        writeWav (fClick, 40.0, [] (double t)
        {
            const double beat = 60.0 / 76.0;
            if (t < 1.5) return 0.0f;
            const double k = std::floor ((t - 1.5) / beat);
            const double dt = t - 1.5 - k * beat;
            if (dt > 0.03) return 0.0f;
            const bool acc = ((int) k % 4) == 0;
            return (float) ((acc ? 0.8 : 0.45) * std::exp (-dt / 0.006) * std::sin (2.0 * 3.14159265358979 * (acc ? 2000.0 : 1200.0) * dt));
        });
        std::atomic<bool> finished { false };
        GuideAnalyzer::Result res;
        GuideAnalyzer an ("x", fClick, {}, {}, "auto", [&] (GuideAnalyzer::Result r) { res = std::move (r); finished = true; });
        an.startThread();
        for (int i = 0; i < 300 && ! finished; ++i) juce::Thread::sleep (20);
        CHECK (finished.load());
        std::printf ("analysis: grid %d bpm %.3f first %.4f, note '%s'\n", res.gridOk, res.grid.bpm, res.grid.firstDownbeat, res.note.toRawUTF8());
        CHECK (res.gridOk && std::abs (res.grid.bpm - 76.0) < 0.03 && std::abs (res.grid.firstDownbeat - 1.5) < 0.002);
        CHECK (res.onsets.size() > 40 && ! res.transcribed);
    }

    // ---- 10. mono outputs: a stereo stem summed on one output ---------------------------------------------
    {
        const auto f = dir.getChildFile ("Mono.wav");
        writeWav (f, 4.0, [] (double) { return 0.3f; });
        AudioEngine e (dm);
        e.loadSong (makeSong ({ f }, { 0 }), dir);
        e.setStemMonoOutput (0, 3);
        e.audioDeviceAboutToStart (&device);
        pump (500);
        playNow (e);
        Capture c;
        render (e, c, 1.0);
        const auto a = (size_t) (0.3 * sr), b = (size_t) (0.9 * sr);
        std::printf ("mono out: ch1 %.3f ch2 %.3f ch4 %.3f\n", meanAbs (c.ch[0], a, b), meanAbs (c.ch[1], a, b), meanAbs (c.ch[3], a, b));
        CHECK_NEAR (meanAbs (c.ch[3], a, b), 0.3, 0.002);
        CHECK_NEAR (meanAbs (c.ch[0], a, b), 0.0, 1e-6);
        CHECK_NEAR (meanAbs (c.ch[2], a, b), 0.0, 1e-6);
        CHECK (e.getSong().tracks[0].monoOutput == 3);
        e.setStemMonoOutput (0, -1); // back to the stereo pair 1-2
        Capture c2;
        render (e, c2, 0.5);
        CHECK_NEAR (meanAbs (c2.ch[0], (size_t) (0.2 * sr), (size_t) (0.45 * sr)), 0.3, 0.002);
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 11. arrangement: blocks played in a new order, automatic jumps exactly at block ends -------------
    {
        const auto f = dir.getChildFile ("Blocks.wav");
        writeWav (f, 16.0, [] (double t) { return 0.1f * (float) (1 + (int) (t / 4.0)); }); // 4 s per block: 0.1 .. 0.4
        auto song = makeSong ({ f }, { 0 });
        song.sections.clear();
        for (int i = 0; i < 4; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }
        song.ensureSectionIds();
        auto& arr = song.editableArrangement(); // A C C B
        const int A = song.sections[0].id, B = song.sections[1].id, C = song.sections[2].id;
        arr.blocks = { A, C, C, B };

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        pump (600);
        CHECK (e.playBlocks().size() == 4);
        playNow (e);

        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (18.0 * sr / blockSize); ++b)
        {
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            c.ch[0].insert (c.ch[0].end(), buf[0].begin(), buf[0].end());
            e.housekeeping();
            pump (9);
        }
        auto lvl = [&] (double a, double b) { return meanAbs (c.ch[0], (size_t) (a * sr), (size_t) (b * sr)); };
        std::printf ("arrangement: %.3f %.3f %.3f %.3f  after end %.4f, playing %d\n",
                     lvl (0.5, 3.5), lvl (4.5, 7.5), lvl (8.5, 11.5), lvl (12.5, 15.5), lvl (16.2, 17.5), (int) e.isPlaying());
        CHECK_NEAR (lvl (0.5, 3.5), 0.1, 0.002);
        CHECK_NEAR (lvl (4.5, 7.5), 0.3, 0.002);
        CHECK_NEAR (lvl (8.5, 11.5), 0.3, 0.002);
        CHECK_NEAR (lvl (12.5, 15.5), 0.2, 0.002);
        CHECK_NEAR (lvl (16.2, 17.5), 0.0, 1e-6);   // stopped at the end of the last block
        CHECK (! e.isPlaying());
        // the jump lands on the block boundary (within the 128-sample cross-fade)
        size_t at = 0;
        for (size_t i = (size_t) (3.5 * sr); i < c.ch[0].size(); ++i) if (c.ch[0][i] > 0.2f) { at = i; break; }
        std::printf ("first jump at %.4f s (expected 4.0000)\n", (double) at / sr);
        CHECK_NEAR ((double) at / sr, 4.0, 0.004);
        e.audioDeviceStopped();
    }

    // ---- 12. loop: a block repeats from its start until the loop is switched off ---------------------------
    {
        const auto f = dir.getChildFile ("Blocks.wav");
        writeWav (f, 16.0, [] (double t) { return 0.1f * (float) (1 + (int) (t / 4.0)); });
        auto song = makeSong ({ f }, { 0 });
        song.sections.clear();
        for (int i = 0; i < 4; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }
        AudioEngine e (dm);
        e.loadSong (song, dir);          // "Originale": A B C D
        e.audioDeviceAboutToStart (&device);
        pump (600);
        e.toggleBlockLoop (1);           // B in loop, set before starting
        playNow (e);

        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (17.0 * sr / blockSize); ++b)
        {
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            c.ch[0].insert (c.ch[0].end(), buf[0].begin(), buf[0].end());
            e.housekeeping();
            pump (9);
        }
        auto lvl = [&] (double a, double b) { return meanAbs (c.ch[0], (size_t) (a * sr), (size_t) (b * sr)); };
        std::printf ("repeat: %.3f | %.3f %.3f | %.3f\n", lvl (0.5, 3.5), lvl (4.5, 7.5), lvl (8.5, 11.5), lvl (12.5, 15.5));
        CHECK_NEAR (lvl (0.5, 3.5), 0.1, 0.002);   // A
        CHECK_NEAR (lvl (4.5, 7.5), 0.2, 0.002);   // B
        CHECK_NEAR (lvl (8.5, 11.5), 0.2, 0.002);  // B once more (repeat)
        CHECK_NEAR (lvl (12.5, 15.5), 0.3, 0.002); // then C: the repeat switched itself off
        CHECK (! e.isBlockLooped (1));
        e.stop();
        // A repeats, then a jump to D before it has: A is over, D and C (chosen for later) stay
        pump (300);
        e.locateBlock (0);
        e.toggleBlockLoop (0);
        e.toggleBlockLoop (2);
        CHECK (e.isBlockLooped (0) && e.isBlockLooped (2));
        playNow (e);
        bool asked = false;
        for (int b = 0; b < (int) (4.0 * sr / blockSize) && e.currentBlock() != 3; ++b)
        {
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            e.housekeeping();
            if (b == 40) { e.requestBlockJump (3); e.toggleBlockLoop (3); asked = true; }
            pump (9);
        }
        e.housekeeping();
        CHECK (asked && e.currentBlock() == 3);
        CHECK (! e.isBlockLooped (0));
        CHECK (e.isBlockLooped (2) && e.isBlockLooped (3));
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 13. guide at the junctions: the right announcement, taken from before the target ---------------
    {
        // spoken cues (1.5 s long) that start in the second-to-last bar: before 4 s "B" (0.2),
        // before 8 s "C" (0.3), before 12 s "D" (0.4); silence elsewhere. 2 s per bar, 2 bars per section.
        const auto f = dir.getChildFile ("GuideCues.wav");
        writeWav (f, 16.0, [] (double t)
        {
            for (int k = 1; k <= 3; ++k)
                if (t >= 4.0 * k - 2.5 && t < 4.0 * k - 1.0) return 0.1f * (float) (k + 1);
            return 0.0f;
        });
        auto song = makeSong ({ f }, { 0 });
        song.tracks[0].name = "Guide";
        song.tracks[0].role = (int) pbc::TrackRole::Guide;
        song.sections.clear();
        for (int i = 0; i < 4; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }
        song.ensureSectionIds();
        auto& arr = song.editableArrangement();
        arr.blocks = { song.sections[0].id, song.sections[2].id, song.sections[2].id, song.sections[1].id }; // A C C B

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        pump (600);
        playNow (e);
        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (16.0 * sr / blockSize); ++b)
        {
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            c.ch[0].insert (c.ch[0].end(), buf[0].begin(), buf[0].end());
            e.housekeeping();
            pump (9);
        }
        auto lvl = [&] (double a, double b2) { return meanAbs (c.ch[0], (size_t) (a * sr), (size_t) (b2 * sr)); };
        // cue heard before each block, and silence where nothing should be said
        const double at[4] = { 1.5, 5.5, 9.5, 13.5 }, expected[4] = { 0.3, 0.3, 0.2, 0.3 };
        std::printf ("guide at junctions:");
        for (int i = 0; i < 4; ++i)
        {
            const double v = lvl (at[i] + 0.1, at[i] + 1.4);
            std::printf (" %.3f", v);
            CHECK_NEAR (v, expected[i], 0.001);
            CHECK_NEAR (lvl (at[i] - 1.3, at[i] - 0.1), 0.0, 0.001);       // before the cue: silent
        }
        std::printf ("\n");
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 13b. repeat in "Originale": the repeated block is announced, then the natural next one ------------
    {
        const auto f = dir.getChildFile ("GuideCues2.wav");
        writeWav (f, 16.0, [] (double t)
        {
            for (int k = 1; k <= 3; ++k)
                if (t >= 4.0 * k - 2.5 && t < 4.0 * k - 1.0) return 0.1f * (float) (k + 1);
            return 0.0f;
        });
        auto song = makeSong ({ f }, { 0 });
        song.tracks[0].name = "GUIDA_64_SS";
        song.tracks[0].role = (int) pbc::guessTrackRole (song.tracks[0].name);
        song.sections.clear();
        for (int i = 0; i < 4; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        pump (600);
        playNow (e);
        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (12.0 * sr / blockSize); ++b)
        {
            if (b == (int) (4.5 * sr / blockSize)) e.toggleBlockLoop (1); // repeat pressed while B plays, before its cue
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            c.ch[0].insert (c.ch[0].end(), buf[0].begin(), buf[0].end());
            e.housekeeping();
            pump (9);
        }
        auto lvl = [&] (double a, double b2) { return meanAbs (c.ch[0], (size_t) (a * sr), (size_t) (b2 * sr)); };
        std::printf ("repeat + guide: before repeat %.3f (want 0.2), second pass %.3f (want 0.3)\n", lvl (5.6, 6.9), lvl (9.6, 10.9));
        CHECK_NEAR (lvl (5.6, 6.9), 0.2, 0.001);
        CHECK_NEAR (lvl (9.6, 10.9), 0.3, 0.001);
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 13c. repeat with a real-world guide: cue word two bars ahead, then "1 2 3 4" in the last bar ------
    // (like GUIDA_64_SS: the word comes ~7.5 s before the part, the count after a ~3 s pause)
    {
        const auto f = dir.getChildFile ("GuideCues3.wav");
        writeWav (f, 48.0, [] (double t)
        {
            for (int k = 1; k <= 2; ++k)
            {
                const double T = 16.0 * k; // part boundaries at 16 and 32 s
                if (t >= T - 7.5 && t < T - 6.9) return 0.1f * (float) (k + 1);            // the word: 0.2, then 0.3
                for (int c = 4; c >= 1; --c)
                    if (t >= T - 0.94 * c && t < T - 0.94 * c + 0.38) return 0.05f;         // the count
            }
            return 0.0f;
        });
        auto song = makeSong ({ f }, { 0 });
        song.tracks[0].name = "GUIDA_64_SS";
        song.tracks[0].role = (int) pbc::guessTrackRole (song.tracks[0].name);
        song.sections.clear();
        for (int i = 0; i < 3; ++i) { pbc::Section sc; sc.startBar = i * 8; sc.lengthBars = 8; song.sections.push_back (sc); }

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        pump (600);
        e.locate ((int64_t) (14.0 * sr));
        pump (100);
        playNow (e);
        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (16.5 * sr / blockSize); ++b)          // 14 s .. 30.5 s
        {
            if (b == (int) (4.0 * sr / blockSize)) e.toggleBlockLoop (1); // repeat pressed at 18 s, while the 2nd part plays
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            c.ch[0].insert (c.ch[0].end(), buf[0].begin(), buf[0].end());
            e.housekeeping();
            pump (9);
        }
        auto lvl = [&] (double a, double b2) { return meanAbs (c.ch[0], (size_t) ((a - 14.0) * sr), (size_t) ((b2 - 14.0) * sr)); };
        std::printf ("repeat + two-bar cue: word before the repeat %.3f (want 0.2, the repeated part), count %.3f\n",
                     lvl (24.55, 25.05), lvl (28.30, 28.60));
        CHECK_NEAR (lvl (24.55, 25.05), 0.2, 0.001);
        CHECK_NEAR (lvl (28.30, 28.60), 0.05, 0.001);
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 14. generated guide (empty song): count-in and announcements from the user's files ---------------
    {
        const auto kitDir = dir.getChildFile ("Kit");
        kitDir.createDirectory();
        auto burst = [] (double len) { return [len] (double t) { return t < len ? (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 300.0 * t)) : 0.0f; }; };
        for (auto n : { "1", "2", "3", "4" }) writeWav (kitDir.getChildFile (juce::String (n) + ".wav"), 0.12, burst (0.1), 44100.0);
        writeWav (kitDir.getChildFile ("Strofa.wav"), 0.4, burst (0.3), 44100.0);
        writeWav (kitDir.getChildFile ("leggimi.wav"), 0.4, burst (0.3), 44100.0); // not a cue: ignored

        pbc::Song song;
        song.title = "Vuota";
        song.tempo = pbc::TempoMap (120.0, { 4, 4 }, 2.0);
        song.generatedGuide = true;
        auto add = [&] (int start, int len, int part) { pbc::Section sc; sc.startBar = start; sc.lengthBars = len; song.sections.push_back (sc); pbc::setSectionPart (song, (int) song.sections.size() - 1, part); };
        add (-1, 1, pbc::CountIn); add (0, 2, pbc::Intro); add (2, 2, pbc::Strofa);

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        const auto kr = e.loadGuideKit (kitDir);
        std::printf ("kit: %s (%s)\n", kr.message.toRawUTF8(), e.guideKitCues().joinIntoString (", ").toRawUTF8());
        CHECK (kr.ok && e.guideKitCues().size() == 5 && e.generatedGuideActive());
        e.setGuideChannel (3);
        pump (300);
        e.housekeeping();
        playNow (e);
        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (11.0 * sr / blockSize); ++b)
        {
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            c.ch[3].insert (c.ch[3].end(), buf[3].begin(), buf[3].end());
            e.housekeeping();
            pump (5);
        }
        std::vector<double> onsets;
        double lastOn = -1.0;
        for (size_t i = 0; i < c.ch[3].size(); ++i)
            if (std::abs (c.ch[3][i]) > 0.02f)
            {
                const double t = (double) i / sr;
                if (t - lastOn > 0.25) onsets.push_back (t);
                lastOn = t;
            }
        std::printf ("generated guide onsets:");
        for (double t : onsets) std::printf (" %.3f", t);
        std::printf ("  playing %d\n", (int) e.isPlaying());
        const double want[5] = { 0.0, 0.5, 1.0, 1.5, 4.0 };
        CHECK (onsets.size() == 5);
        for (size_t i = 0; i < onsets.size() && i < 5; ++i) CHECK_NEAR (onsets[i], want[i], 0.003);
        CHECK (! e.isPlaying()); // the empty song ended with its last block (10 s)
        e.audioDeviceStopped();
    }

    // ---- 15. fade of the sequence: stems fade, the click goes on, a chosen block brings them back ---------
    {
        const auto f = dir.getChildFile ("Seq.wav");
        writeWav (f, 30.0, [] (double) { return 0.25f; });
        auto song = makeSong ({ f }, { 0 });
        song.sections.clear();
        for (int i = 0; i < 5; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }
        AudioEngine e (dm);
        e.loadSong (song, dir);

        e.setClickEnabled (true);
        e.setClickChannel (2);
        e.audioDeviceAboutToStart (&device);
        pump (600);
        playNow (e);
        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (12.0 * sr / blockSize); ++b)
        {
            if (b == (int) (1.0 * sr / blockSize)) e.fadeOutSequence (1.0);
            if (b == (int) (5.3 * sr / blockSize)) e.requestBlockJump (0);   // back to the first block, on the next bar (6 s)
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            for (int ch : { 0, 2 }) c.ch[(size_t) ch].insert (c.ch[(size_t) ch].end(), buf[(size_t) ch].begin(), buf[(size_t) ch].end());
            e.housekeeping();
            pump (6);
        }
        auto lvl = [&] (int ch, double a, double b) { return meanAbs (c.ch[(size_t) ch], (size_t) (a * sr), (size_t) (b * sr)); };
        std::printf ("sequence fade: stems %.3f -> %.3f -> %.3f, click %.4f / %.4f, playing %d\n",
                     lvl (0, 0.2, 0.9), lvl (0, 2.5, 5.5), lvl (0, 6.2, 7.5), lvl (2, 0.0, 2.0), lvl (2, 2.5, 5.5), (int) e.isPlaying());
        CHECK_NEAR (lvl (0, 0.2, 0.9), 0.25, 0.002);
        CHECK_NEAR (lvl (0, 2.5, 5.5), 0.0, 1e-4);          // faded
        CHECK (lvl (2, 2.5, 5.5) > 0.3 * lvl (2, 0.0, 2.0)); // click still there
        CHECK_NEAR (lvl (0, 6.2, 7.5), 0.25, 0.002);        // back with the chosen block
        CHECK (e.isPlaying() && ! e.isSequenceFaded());
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 16. loop lanes: fitted to the song tempo, aligned to bar 1, only in the sections that enable them ---
    {
        // a 1-bar loop at 100 BPM (2.4 s): a click at its start; the song is 120 BPM (2 s per bar)
        const auto f = dir.getChildFile ("Shaker 100bpm.wav");
        writeWav (f, 2.4, [] (double t) { return t < 0.02 ? 0.6f : 0.05f; }, 44100.0);
        pbc::Song song;
        song.title = "Loop";
        song.tempo = pbc::TempoMap (120.0, { 4, 4 }, 0.0);
        for (int i = 0; i < 3; ++i) { pbc::Section sc; sc.startBar = i * 2; sc.lengthBars = 2; song.sections.push_back (sc); }
        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        const auto r = e.addLoopLane (f);
        std::printf ("loop lane: %s\n", r.message.toRawUTF8());
        CHECK (r.ok && e.numLoopLanes() == 1);
        e.toggleLoopCell (1, 0);       // only in the second section (bars 2-3 = 4..8 s)
        e.setLoopOutput (0, 3, 0);     // mono on output 4
        pump (300);
        playNow (e);
        Capture c;
        render (e, c, 10.0);
        auto lvl = [&] (double a, double b) { return meanAbs (c.ch[3], (size_t) (a * sr), (size_t) (b * sr)); };
        std::printf ("loop: off %.4f, on %.4f, off %.4f\n", lvl (0.5, 3.9), lvl (4.1, 7.9), lvl (8.1, 9.9));
        CHECK (lvl (0.5, 3.9) < 1e-4 && lvl (8.1, 9.9) < 1e-4 && lvl (4.1, 7.9) > 0.02);
        // the loop's own hit falls on the bar lines of the song (4 s and 6 s)
        for (double bar : { 4.0, 6.0 })
        {
            size_t at = 0;
            for (size_t i = (size_t) ((bar - 0.2) * sr); i < (size_t) ((bar + 0.2) * sr); ++i)
                if (std::abs (c.ch[3][i]) > 0.15f) { at = i; break; }
            std::printf ("  loop hit at %.4f s (bar line %.1f)\n", (double) at / sr, bar);
            CHECK_NEAR ((double) at / sr, bar, 0.01);
        }
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 17. built-in English kit; in an arrangement the generated guide replaces the guide track ---------
    {
        const auto kitDir = juce::File (__FILE__).getParentDirectory().getParentDirectory().getChildFile ("app/guidekit");
        const auto f = dir.getChildFile ("GuideTrack.wav");
        writeWav (f, 20.0, [] (double) { return 0.3f; });
        auto song = makeSong ({ f }, { 0 });
        song.tracks[0].name = "Guide";
        song.tracks[0].role = (int) pbc::TrackRole::Guide;
        song.sections.clear();
        auto add = [&] (int start, int len, int part) { pbc::Section sc; sc.startBar = start; sc.lengthBars = len; song.sections.push_back (sc); pbc::setSectionPart (song, (int) song.sections.size() - 1, part); };
        add (0, 2, pbc::Intro); add (2, 2, pbc::Strofa); add (4, 2, pbc::Ritornello);
        song.ensureSectionIds();

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        const auto kr = e.loadGuideKit (kitDir);
        std::printf ("built-in kit: %s\n", kr.message.toRawUTF8());
        CHECK (kr.ok && e.guideKitCues().size() == 44);
        e.setGuideChannel (3);
        CHECK (! e.generatedGuideActive());                    // "Original": the song's own guide
        auto& s2 = e.songForEditing();
        auto& arr = s2.editableArrangement();                  // Intro, Chorus, Chorus
        arr.blocks = { s2.sections[0].id, s2.sections[2].id, s2.sections[2].id };
        e.arrangementChanged (0);
        e.housekeeping();
        CHECK (! e.generatedGuideActive());                    // an arrangement alone does not switch it on
        e.setOriginalGuideInArrangements (false);              // "Generata" chosen for this song
        e.housekeeping();
        CHECK (e.generatedGuideActive());
        pump (300);
        playNow (e);
        Capture c;
        std::vector<std::vector<float>> buf (numOut, std::vector<float> ((size_t) blockSize));
        float* ptrs[numOut];
        for (int i = 0; i < numOut; ++i) ptrs[i] = buf[(size_t) i].data();
        for (int b = 0; b < (int) (6.0 * sr / blockSize); ++b)
        {
            e.audioDeviceIOCallbackWithContext (nullptr, 0, ptrs, numOut, blockSize, {});
            for (int ch : { 0, 3 }) c.ch[(size_t) ch].insert (c.ch[(size_t) ch].end(), buf[(size_t) ch].begin(), buf[(size_t) ch].end());
            e.housekeeping();
            pump (5);
        }
        const double orig = meanAbs (c.ch[0], (size_t) (0.5 * sr), (size_t) (5.5 * sr));
        double cueAt = -1.0;
        for (size_t i = 0; i < c.ch[3].size(); ++i) if (std::abs (c.ch[3][i]) > 0.02f) { cueAt = (double) i / sr; break; }
        std::printf ("arrangement guide: original guide %.4f (muted), generated \"Chorus\" starts at %.3f s (bar 2 = 2.000)\n", orig, cueAt);
        CHECK (orig < 1e-4);
        CHECK_NEAR (cueAt, 2.0, 0.01); // announces the chorus on the first beat of the intro's last bar
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 18. empty song: tempo changed while playing, the playhead stays on the same bar ---------------
    {
        pbc::Song song;
        song.title = "vuota";
        song.tempo = pbc::TempoMap (120.0); // 1 bar = 2 s
        song.analysed = true;
        auto add = [&] (int start, int len, int part) { pbc::Section sc; sc.startBar = start; sc.lengthBars = len; song.sections.push_back (sc); pbc::setSectionPart (song, (int) song.sections.size() - 1, part); };
        add (0, 4, pbc::Intro); add (4, 4, pbc::Strofa);
        song.ensureSectionIds();

        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        e.setClickChannel (2);
        e.setClickLevels (1.0f, 0.7f, 0.0f, 0.0f);
        e.setClickEnabled (true);
        playNow (e);
        Capture c;
        render (e, c, 3.0);                                  // bar 1.5
        const double barBefore = e.getSong().tempo.secondsToBar (e.positionSeconds());
        CHECK (e.setSongBpm (60.0));                          // 1 bar = 4 s
        Capture c2;
        render (e, c2, 3.0);
        const double barAfter = e.getSong().tempo.secondsToBar (e.positionSeconds());
        // click spacing after the change: one per second
        std::vector<double> on;
        const auto& v = c2.ch[2];
        for (size_t i = 1; i < v.size(); ++i)
            if (std::abs (v[i]) > 0.05f && (on.empty() || (double) i / sr - on.back() > 0.2)) on.push_back ((double) i / sr);
        std::printf ("tempo 120 -> 60 while playing: bar %.3f -> %.3f after 3 s; clicks at", barBefore, barAfter);
        for (auto t : on) std::printf (" %.3f", t);
        std::printf ("\n");
        CHECK_NEAR (barAfter - barBefore, 0.75, 0.05);       // 3 s at 60 BPM = 3 beats = 0.75 bar
        CHECK (on.size() >= 2);
        if (on.size() >= 2) CHECK_NEAR (on[1] - on[0], 1.0, 0.01);
        CHECK (e.getSong().sections[1].startBar == 4);        // the parts stay in bars
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 19. song transitions: the next song starts on the exact sample, then hands over without a seam ---
    for (int order = 0; order < 2; ++order) // the device may call the two engines in either order
    {
        const auto fa = dir.getChildFile ("SongA.wav"), fb = dir.getChildFile ("SongB.wav");
        writeWav (fa, 6.0, [] (double) { return 0.25f; });
        writeWav (fb, 12.0, [] (double) { return 0.5f; });
        auto a = makeSong ({ fa }, { 0 });
        a.lengthSeconds = 6.0;
        for (int i = 0; i < 3; ++i) { a.sections[(size_t) i].startBar = i; a.sections[(size_t) i].lengthBars = 1; } // 3 x 2 s
        auto b = makeSong ({ fb }, { 0 });
        b.lengthSeconds = 12.0;
        for (int i = 0; i < 3; ++i) { b.sections[(size_t) i].startBar = i * 2; b.sections[(size_t) i].lengthBars = 2; } // 3 x 4 s

        AudioEngine ea (dm), eb (dm), ec (dm);
        ea.loadSong (a, dir); eb.loadSong (b, dir); ec.loadSong (b, dir);
        for (auto* e : { &ea, &eb, &ec }) e->audioDeviceAboutToStart (&device);
        pump (400);
        const int64_t trigger = (int64_t) (4.0 * sr) + 77; // not on a block boundary on purpose
        eb.armStartWith (&ea, trigger, -1, false);
        playNow (ea);

        std::vector<float> outv;
        std::vector<std::vector<float>> bufA (numOut, std::vector<float> ((size_t) blockSize)), bufB = bufA, bufC = bufA;
        float* pa[numOut]; float* pb[numOut]; float* pc[numOut];
        for (int i = 0; i < numOut; ++i) { pa[i] = bufA[(size_t) i].data(); pb[i] = bufB[(size_t) i].data(); pc[i] = bufC[(size_t) i].data(); }
        int64_t hand = -1;
        for (int blk = 0; blk < (int) (10.0 * sr / blockSize); ++blk)
        {
            ++AudioEngine::deviceBlock; // what the BlockClock does on the device
            if (order == 0) { ea.audioDeviceIOCallbackWithContext (nullptr, 0, pa, numOut, blockSize, {}); eb.audioDeviceIOCallbackWithContext (nullptr, 0, pb, numOut, blockSize, {}); ec.audioDeviceIOCallbackWithContext (nullptr, 0, pc, numOut, blockSize, {}); }
            else            { ec.audioDeviceIOCallbackWithContext (nullptr, 0, pc, numOut, blockSize, {}); eb.audioDeviceIOCallbackWithContext (nullptr, 0, pb, numOut, blockSize, {}); ea.audioDeviceIOCallbackWithContext (nullptr, 0, pa, numOut, blockSize, {}); }
            for (int i = 0; i < blockSize; ++i) outv.push_back (bufA[0][(size_t) i] + bufB[0][(size_t) i] + bufC[0][(size_t) i]);
            ea.housekeeping(); eb.housekeeping(); ec.housekeeping();
            // the old song has ended and the next one plays: hand it over to the third engine (as the app does)
            if (hand < 0 && ! ea.isPlaying() && eb.isPlaying() && blk * blockSize > (int) (6.5 * sr))
            {
                hand = eb.positionNow() + (int64_t) (1.0 * sr) + 133;
                ec.locate (hand);
                eb.setForcedStop (hand);
                ec.armStartWith (&eb, hand, -1, false);
            }
            pump (2);
        }
        int firstB = -1;
        for (size_t i = 0; i < outv.size(); ++i) if (outv[i] > 0.6f) { firstB = (int) i; break; }
        // the handover: from the third engine's start the sum must stay 0.5 (no gap = 0, no double = 1.0)
        float mn = 10.0f, mx = 0.0f;
        const size_t from = (size_t) (7.0 * sr), to = (size_t) (9.9 * sr);
        for (size_t i = from; i < to && i < outv.size(); ++i) { mn = std::min (mn, outv[i]); mx = std::max (mx, outv[i]); }
        std::printf ("transition (order %d): next song starts at sample %d (want %d), A ends %s; handover %s at %lld, level %.3f..%.3f, starts %d/%d\n",
                     order, firstB, (int) trigger, ea.isPlaying() ? "no" : "yes", ec.isPlaying() ? "done" : "NOT done", (long long) hand,
                     mn, mx, eb.startsFiredCount(), ec.startsFiredCount());
        CHECK (firstB == (int) trigger);
        CHECK (! ea.isPlaying());
        CHECK (ec.isPlaying() && ! eb.isPlaying());
        CHECK_NEAR (mn, 0.5, 1e-4);
        CHECK_NEAR (mx, 0.5, 1e-4);
        for (auto* e : { &ea, &eb, &ec }) { e->stop(); e->audioDeviceStopped(); }
    }

    // ---- 19a. the last part of an arrangement reached with a jump: the next song still starts with it ------
    for (int order = 0; order < 2; ++order)
    {
        const auto fa = dir.getChildFile ("SongA.wav"), fb = dir.getChildFile ("SongB.wav");
        auto a = makeSong ({ fa }, { 0 });
        a.lengthSeconds = 6.0;
        for (int i = 0; i < 3; ++i) { a.sections[(size_t) i].startBar = i; a.sections[(size_t) i].lengthBars = 1; }
        a.syncArrangements();
        a.newArrangementFromCurrent ("1 3 2");
        std::swap (a.arrangements.back().blocks[1], a.arrangements.back().blocks[2]);
        auto b = makeSong ({ fb }, { 0 });
        b.lengthSeconds = 12.0;
        AudioEngine ea (dm), eb (dm);
        ea.loadSong (a, dir); eb.loadSong (b, dir);
        for (auto* e : { &ea, &eb }) e->audioDeviceAboutToStart (&device);
        pump (400);
        CHECK (ea.playBlocks().size() == 3 && ea.playBlocks()[1].end != ea.playBlocks()[2].start);
        const int shift = 77; // so that the jump falls inside a buffer
        ea.locate (shift);
        eb.armStartWith (&ea, ea.playBlocks().back().start, 2, false);
        playNow (ea);
        std::vector<std::vector<float>> bufA (numOut, std::vector<float> ((size_t) blockSize)), bufB = bufA;
        float* pa[numOut]; float* pb[numOut];
        for (int i = 0; i < numOut; ++i) { pa[i] = bufA[(size_t) i].data(); pb[i] = bufB[(size_t) i].data(); }
        int firstB = -1;
        for (int blk = 0; blk < (int) (5.0 * sr / blockSize) && firstB < 0; ++blk)
        {
            ++AudioEngine::deviceBlock;
            if (order == 0) { ea.audioDeviceIOCallbackWithContext (nullptr, 0, pa, numOut, blockSize, {}); eb.audioDeviceIOCallbackWithContext (nullptr, 0, pb, numOut, blockSize, {}); }
            else            { eb.audioDeviceIOCallbackWithContext (nullptr, 0, pb, numOut, blockSize, {}); ea.audioDeviceIOCallbackWithContext (nullptr, 0, pa, numOut, blockSize, {}); }
            for (int i = 0; i < blockSize && firstB < 0; ++i) if (bufB[0][(size_t) i] > 0.4f) firstB = blk * blockSize + i;
            ea.housekeeping(); eb.housekeeping();
            pump (2);
        }
        std::printf ("overlap after a jump (order %d): next song at sample %d (want %d)\n", order, firstB, (int) (4.0 * sr) - shift);
        CHECK (firstB == (int) (4.0 * sr) - shift);
        for (auto* e : { &ea, &eb }) { e->stop(); e->audioDeviceStopped(); }
    }

    // ---- 19b. AutoLink: the next song starts on the sample after the last one of this song ---------------
    for (int order = 0; order < 2; ++order)
    {
        const auto fa = dir.getChildFile ("SongA.wav"), fb = dir.getChildFile ("SongB.wav");
        auto a = makeSong ({ fa }, { 0 });
        a.lengthSeconds = 6.0;
        for (int i = 0; i < 3; ++i) { a.sections[(size_t) i].startBar = i; a.sections[(size_t) i].lengthBars = 1; }
        auto b = makeSong ({ fb }, { 0 });
        b.lengthSeconds = 12.0;
        AudioEngine ea (dm), eb (dm);
        ea.loadSong (a, dir); eb.loadSong (b, dir);
        for (auto* e : { &ea, &eb }) e->audioDeviceAboutToStart (&device);
        pump (300);
        ea.housekeeping();
        const int64_t end = ea.songEndSample();
        eb.armStartWith (&ea, end, (int) ea.playBlocks().size() - 1, false);
        ea.locate ((int64_t) (4.5 * sr));
        pump (200);
        playNow (ea);
        std::vector<float> outv;
        std::vector<std::vector<float>> bufA (numOut, std::vector<float> ((size_t) blockSize)), bufB = bufA;
        float* pa[numOut]; float* pb[numOut];
        for (int i = 0; i < numOut; ++i) { pa[i] = bufA[(size_t) i].data(); pb[i] = bufB[(size_t) i].data(); }
        for (int blk = 0; blk < (int) (3.0 * sr / blockSize); ++blk)
        {
            ++AudioEngine::deviceBlock;
            if (order == 0) { ea.audioDeviceIOCallbackWithContext (nullptr, 0, pa, numOut, blockSize, {}); eb.audioDeviceIOCallbackWithContext (nullptr, 0, pb, numOut, blockSize, {}); }
            else            { eb.audioDeviceIOCallbackWithContext (nullptr, 0, pb, numOut, blockSize, {}); ea.audioDeviceIOCallbackWithContext (nullptr, 0, pa, numOut, blockSize, {}); }
            for (int i = 0; i < blockSize; ++i) outv.push_back (bufA[0][(size_t) i] + bufB[0][(size_t) i]);
            ea.housekeeping(); eb.housekeeping();
            pump (2);
        }
        const size_t at = (size_t) (end - (int64_t) (4.5 * sr)); // index of the song end in the capture
        float mn = 10.0f, mx = 0.0f;
        for (size_t i = at - 2000; i < at + 2000 && i < outv.size(); ++i) { mn = std::min (mn, outv[i]); mx = std::max (mx, outv[i]); }
        std::printf ("autolink (order %d): end at %lld, around it %.3f..%.3f, just before %.3f, just after %.3f\n",
                     order, (long long) end, mn, mx, outv[at - 1], outv[at]);
        CHECK_NEAR (outv[at - 1], 0.25, 1e-4);
        CHECK_NEAR (outv[at], 0.5, 1e-4);
        CHECK (mn > 0.2f && mx < 0.55f); // no gap, no overlap
        for (auto* e : { &ea, &eb }) { e->stop(); e->audioDeviceStopped(); }
    }

    // ---- 20. pads by key: background load, switch of key, cutoff --------------------------------
    {
        const auto padLow = dir.getChildFile ("padC.wav"), padHigh = dir.getChildFile ("padD.wav");
        writeWav (padLow, 30.0, [] (double t) { return 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 220.0 * t); });
        writeWav (padHigh, 30.0, [] (double t) { return 0.3f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 6000.0 * t); });
        AudioEngine e (dm);
        e.audioDeviceAboutToStart (&device);
        e.setPadGainDb (0.0f);
        e.setPadWanted (true);
        e.loadPadAsync (padLow);
        CHECK (e.padLoading());
        bool installed = false;
        for (int i = 0; i < 300 && ! installed; ++i) { pump (10); installed = e.installReadyPad(); }
        CHECK (installed);
        CHECK (! e.padLoading());
        CHECK (e.currentPadFile() == padLow);
        Capture c1;
        render (e, c1, 3.0); // 2 s fade in
        const double low = meanAbs (c1.ch[0], (size_t) (2.5 * sr), (size_t) (3.0 * sr));
        std::printf ("pad by key: steady level %.3f\n", low);
        CHECK (low > 0.12); // a 0.3 sine: mean |x| about 0.19

        // a newer request wins over an older one
        e.loadPadAsync (padLow);
        e.loadPadAsync (padHigh);
        installed = false;
        for (int i = 0; i < 300 && ! installed; ++i) { pump (10); installed = e.installReadyPad(); }
        CHECK (installed && e.currentPadFile() == padHigh);
        Capture c2;
        render (e, c2, 7.0); // a 6 s equal-power cross-fade
        const double mid = meanAbs (c2.ch[0], (size_t) (2.8 * sr), (size_t) (3.2 * sr));
        const double open = meanAbs (c2.ch[0], (size_t) (6.5 * sr), (size_t) (7.0 * sr));
        std::printf ("pad cross-fade: middle %.3f, after %.3f\n", mid, open);
        CHECK (mid > open * 0.8 && mid < open * 1.25); // no dip, no bump in the middle

        // cutoff at 500 Hz: the 6 kHz pad almost disappears; open again: it comes back
        e.setPadCutoff (500.0f);
        Capture c3;
        render (e, c3, 1.0);
        const double closed = meanAbs (c3.ch[0], (size_t) (0.5 * sr), (size_t) (1.0 * sr));
        e.setPadCutoff (20000.0f);
        Capture c4;
        render (e, c4, 1.0);
        const double reopened = meanAbs (c4.ch[0], (size_t) (0.5 * sr), (size_t) (1.0 * sr));
        std::printf ("pad cutoff: open %.3f, 500 Hz %.4f, open again %.3f\n", open, closed, reopened);
        CHECK (open > 0.12);
        CHECK (closed < open * 0.05);
        CHECK (reopened > open * 0.7); // a pure sine through the loop seam wobbles a little: it comes back, that is the point

        e.clearPad();
        CHECK (! e.hasPad() && ! e.isPadPlaying());
        e.audioDeviceStopped();
    }

    // ---- 21. click first: the click alone, then the sequence starts on the next downbeat ------------
    {
        AudioEngine e (dm);
        e.loadSong (makeSong ({ fileA }, { 0 }), dir); // 120 BPM: one bar = 2 s
        e.audioDeviceAboutToStart (&device);
        pump (500);
        e.setClickLevels (1.0f, 0.7f, 0.0f, 0.0f);
        e.setClickChannel (5);
        e.setClickEnabled (false); // a multitrack: its own click track
        e.startClickFirst();
        CHECK (e.isClickFirst() && ! e.isPlaying());
        Capture c;
        render (e, c, 1.3);
        double clickPeak = 0.0;
        for (float v : c.ch[5]) clickPeak = std::max (clickPeak, (double) std::abs (v));
        CHECK (clickPeak > 0.4);                                 // the click sounds
        CHECK_NEAR (meanAbs (c.ch[0], 0, c.size()), 0.0, 1.0e-6); // the sequence does not
        e.armClickFirstStart(); // at 1.3 s (beat 2.6): a bar of count, so the downbeat at 4.0 s (not the one at 2.0)
        render (e, c, 3.5);
        size_t first = 0;
        while (first < c.size() && std::abs (c.ch[0][first]) < 1.0e-4f) ++first;
        std::printf ("click first: sequence starts at %.4f s (downbeat after a bar of count: 4.0000)\n", (double) first / sr);
        CHECK (first == (size_t) (4.0 * sr));
        CHECK (e.isPlaying() && ! e.isClickFirst());
        CHECK_NEAR (e.positionSeconds(), (double) c.size() / sr - 4.0, 0.001); // the song from its start, since the downbeat
        e.stop();

        // a song with a pick-up: bar 1 is 0.5 s (one beat) into the file, the sequence starts at the file start.
        // It must start on beat 4 of the click, so that its bar 1 falls on the click's 1.
        auto pick = makeSong ({ fileA }, { 0 });
        pick.tempo.setFirstBarSeconds (0.5);
        e.loadSong (pick, dir);
        pump (300);
        e.startClickFirst();
        Capture p;
        render (e, p, 1.3);
        e.armClickFirstStart(); // earliest 1.3 s + 3.5 beats = beat 6.1 -> beat 7 (= 3.5 s), the beat before a 1
        render (e, p, 3.0);
        size_t pf = 0;
        while (pf < p.size() && std::abs (p.ch[0][pf]) < 1.0e-4f) ++pf;
        std::printf ("click first with a pick-up: starts at %.4f s (want 3.5000), its bar 1 at 4.0000 = a 1 of the click\n", (double) pf / sr);
        CHECK (pf == (size_t) (3.5 * sr));
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 22. MIDI clock: locked to the audio position, delayed by the latency, continuous on jumps ----
    {
        MidiClock clock;
        std::vector<std::pair<int, double>> got; // 0 = clock, 1 = start, 2 = stop, 3 = continue
        std::mutex m;
        clock.setTestSink ([&] (const juce::MidiMessage& msg, double ms)
        {
            const std::lock_guard<std::mutex> l (m);
            const int kind = msg.isMidiClock() ? 0 : msg.isMidiStart() ? 1 : msg.isMidiStop() ? 2 : msg.isMidiContinue() ? 3 : 4;
            got.emplace_back (kind, ms);
        });
        clock.setDelayMs (20.0);
        const double bpm = 120.0; // a pulse every 1000/48 ms
        pump (50);
        {
            const std::lock_guard<std::mutex> l (m);
            got.clear(); // the free-running pulses while stopped
        }
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        // the audio "plays" from beat 0 at t0; after 1 s it jumps back 2 bars (an arrangement), in phase
        double lastUpdate = 0.0;
        while (juce::Time::getMillisecondCounterHiRes() - t0 < 2000.0)
        {
            const double now = juce::Time::getMillisecondCounterHiRes();
            if (now - lastUpdate >= 33.0)
            {
                lastUpdate = now;
                double beat = (now - t0) / 1000.0 * bpm / 60.0;
                if (now - t0 > 1000.0) beat -= 8.0;
                clock.update (bpm, true, beat, now);
            }
            juce::Thread::sleep (2);
        }
        clock.update (bpm, false, 0.0, juce::Time::getMillisecondCounterHiRes());
        pump (30);
        const std::lock_guard<std::mutex> l (m);
        double startMs = -1.0;
        int pulses = 0;
        double worst = 0.0;
        for (const auto& [kind, ms] : got)
        {
            if (kind == 2) break; // stopped: free-running pulses from here on
            if (kind == 1) startMs = ms;
            if (kind == 0 && startMs >= 0.0)
            {
                // pulse n is due at t0 + delay + n * period
                const double due = t0 + 20.0 + pulses * (1000.0 / 48.0);
                worst = std::max (worst, std::abs (ms - due));
                ++pulses;
            }
        }
        std::printf ("midi clock: start %.1f ms after the audio (want 20), %d pulses in ~1.98 s (want ~95), worst timing %.1f ms\n",
                     startMs - t0, pulses, worst);
        CHECK (startMs - t0 > 15.0 && startMs - t0 < 30.0);
        CHECK (pulses >= 92 && pulses <= 98);
        CHECK (worst < 6.0); // no drift, no burst on the jump
    }

    // ---- 23. the song's own click: the app's click is silent where it plays, back where it stops ------
    {
        const auto songClick = dir.getChildFile ("songclick.wav");
        // clicks on every beat for the first 4 s (2 bars at 120), then nothing
        writeWav (songClick, 8.0, [] (double t)
        {
            const double inBeat = std::fmod (t, 0.5);
            return (t < 4.0 && inBeat < 0.01) ? 0.8f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1500.0 * t) : 0.0f;
        });
        auto song = makeSong ({ songClick }, { 0 });
        song.tracks[0].role = (int) pbc::TrackRole::Click;
        CHECK (song.clickEnabledByDefault());
        AudioEngine e (dm);
        e.loadSong (song, dir);
        e.audioDeviceAboutToStart (&device);
        e.setClickLevels (1.0f, 0.7f, 0.0f, 0.0f);
        e.setClickChannel (5);
        e.setClickEnabled (true);
        for (int i = 0; i < 200 && ! e.clickMaskReady(); ++i) pump (10);
        CHECK (e.clickMaskReady());
        playNow (e);
        Capture c;
        render (e, c, 7.5);
        auto peak = [&] (double from, double to) { double p = 0; for (size_t i = (size_t) (from * sr); i < (size_t) (to * sr); ++i) p = std::max (p, (double) std::abs (c.ch[5][i])); return p; };
        const double during = peak (0.0, 3.9), after = peak (4.4, 7.4);
        std::printf ("app click: %.3f while the song's click plays, %.3f after it stops\n", during, after);
        CHECK (during < 1.0e-6);
        CHECK (after > 0.3);
        // the option off: the app's click everywhere
        e.setClickAuto (false);
        e.stop();
        playNow (e);
        Capture c2;
        render (e, c2, 2.0);
        double p2 = 0; for (size_t i = 0; i < c2.size(); ++i) p2 = std::max (p2, (double) std::abs (c2.ch[5][i]));
        CHECK (p2 > 0.3);
        e.stop();
        e.audioDeviceStopped();
    }

    // ---- 23b. a live ending: the song's click drifts, the app's steady one takes over from its bar line ------
    {
        const auto live = dir.getChildFile ("liveclick.wav");
        writeWav (live, 12.0, [] (double t) // 120 BPM up to 6 s (3 bars), then slower and 20 ms early
        {
            const double inBeat = t < 5.98 ? std::fmod (t, 0.5) : std::fmod (t - 5.98, 0.53);
            return inBeat < 0.01 ? 0.8f * (float) std::sin (2.0 * juce::MathConstants<double>::pi * 1500.0 * t) : 0.0f;
        });
        auto song = makeSong ({ live }, { 0 });
        song.tracks[0].role = (int) pbc::TrackRole::Click;
        song.sections.clear();
        for (int k = 0; k < 2; ++k) { pbc::Section x; x.startBar = k * 3; x.lengthBars = 3; song.sections.push_back (x); }
        song.ensureSectionIds();
        pbc::setSectionPart (song, 0, pbc::Strofa);
        pbc::setSectionPart (song, 1, pbc::Finale);
        for (int round = 0; round < 3; ++round) // by itself; switched off for this part; the app's click muted
        {
            song.sections[1].appClick = round == 1 ? 0 : -1;
            AudioEngine e (dm);
            e.loadSong (song, dir);
            e.audioDeviceAboutToStart (&device);
            e.setClickLevels (1.0f, 0.7f, 0.0f, 0.0f);
            e.setClickChannel (5);
            e.setClickEnabled (round != 2);
            for (int i = 0; i < 200 && ! e.clickMaskReady(); ++i) pump (10);
            playNow (e);
            Capture c;
            render (e, c, 11.5);
            auto peak = [&] (int ch, double from, double to) { double p = 0; for (size_t i = (size_t) (from * sr); i < (size_t) (to * sr); ++i) p = std::max (p, (double) std::abs (c.ch[(size_t) ch][i])); return p; };
            CHECK (peak (0, 0.0, 5.7) > 0.3);
            CHECK (peak (5, 0.0, 5.9) < 1.0e-6); // before: only the song's
            if (round == 0)
            {
                CHECK (peak (0, 5.95, 11.4) < 1.0e-6); // from the ending on: only the app's, on the grid, no beat missing
                for (double t = 6.0; t < 11.0; t += 0.5)
                {
                    CHECK (peak (5, t, t + 0.05) > 0.3);
                    CHECK (peak (5, t + 0.2, t + 0.45) < 0.05);
                }
            }
            else
                CHECK (peak (0, 5.95, 11.4) > 0.3);
            e.stop();
            e.audioDeviceStopped();
        }
    }

    // ---- 24. one file missing: the song plays without it, the indexes stay in place; mutes are kept ------
    {
        const auto a = dir.getChildFile ("m-a.wav"), b = dir.getChildFile ("m-gone.wav"), c = dir.getChildFile ("m-c.wav");
        writeWav (a, 6.0, [] (double) { return 0.25f; });
        writeWav (c, 6.0, [] (double) { return 0.10f; });
        auto song = makeSong ({ a, b, c }, { 0, 1, 2 }); // the one in the middle is not there
        AudioEngine e (dm);
        const auto r = e.loadSong (song, dir);
        CHECK (r.ok);
        CHECK (r.missing == 1);
        CHECK (e.numStems() == 3);
        CHECK (! e.isStemMissing (0) && e.isStemMissing (1) && ! e.isStemMissing (2));
        e.audioDeviceAboutToStart (&device);
        e.setClickEnabled (false);
        playNow (e);
        Capture cap;
        render (e, cap, 1.0);
        CHECK_NEAR (meanAbs (cap.ch[0], 24000, 40000), 0.25, 0.01);
        CHECK (meanAbs (cap.ch[2], 24000, 40000) < 1.0e-6);
        CHECK_NEAR (meanAbs (cap.ch[4], 24000, 40000), 0.10, 0.01);
        // a jump with a missing track among the others
        e.requestJump (1);
        Capture cap2;
        render (e, cap2, 2.5);
        CHECK (e.currentSectionIndex() == 1);
        e.setStemMute (2, true);
        CHECK (e.getSong().tracks[2].muted);
        const auto back = Library::songFromVar (juce::JSON::parse (Library::songToJson (e.getSong())));
        CHECK (back.tracks[2].muted && ! back.tracks[0].muted);
        e.stop();
        e.audioDeviceStopped();
        AudioEngine e2 (dm);
        CHECK (e2.loadSong (back, dir).ok);
        CHECK (e2.isStemMuted (2) && ! e2.isStemMuted (0));
        CHECK (! e2.loadSong (makeSong ({ b }, { 0 }), dir).ok); // nothing at all to play: said clearly
    }

    // ---- 25. what is found out about a file is remembered, until the file changes ------------------------
    {
        const auto f = dir.getChildFile ("wave.wav");
        writeWav (f, 5.0, [] (double t) { return 0.5f * (float) std::sin (t * 6000.0) * (t < 2.5 ? 1.0f : 0.3f); });
        const auto cache = dir.getChildFile ("cache");
        auto analyse = [&] (StemPeaks& p, std::vector<StemLoudness>& l)
        {
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            PeakBuilder pb ({ f.getFullPathName() }, [&] (StemPeaks sp, std::vector<StemLoudness> sl) { p = std::move (sp); l = std::move (sl); }, cache);
            pb.startThread();
            pb.waitForThreadToExit (20000);
            return juce::Time::getMillisecondCounterHiRes() - t0;
        };
        StemPeaks p1, p2, p3;
        std::vector<StemLoudness> l1, l2, l3;
        analyse (p1, l1);
        CHECK (cache.getNumberOfChildFiles (juce::File::findFiles) == 1);
        analyse (p2, l2);
        CHECK (p1.size() == 1 && p2.size() == 1 && l1.size() == 1 && l2.size() == 1);
        CHECK (p1[0]->minimum.size() == p2[0]->minimum.size());
        CHECK_NEAR (l1[0].lufs, l2[0].lufs, 1.0e-6);
        CHECK_NEAR (l1[0].truePeak, l2[0].truePeak, 1.0e-6);
        double worst = 0.0;
        for (size_t i = 0; i < p1[0]->minimum.size(); ++i)
            worst = std::max ({ worst, (double) std::abs (p1[0]->minimum[i] - p2[0]->minimum[i]), (double) std::abs (p1[0]->maximum[i] - p2[0]->maximum[i]) });
        CHECK (worst <= 1.0 / 127.0 + 1.0e-6);
        // a damaged cache file is made again
        for (const auto& c : cache.findChildFiles (juce::File::findFiles, false)) c.replaceWithText ("x");
        analyse (p3, l3);
        CHECK (p3[0]->minimum.size() == p1[0]->minimum.size());
        CHECK_NEAR (l3[0].lufs, l1[0].lufs, 1.0e-6);
        // the file changed: measured again
        writeWav (f, 4.0, [] (double t) { return 0.05f * (float) std::sin (t * 6000.0); });
        analyse (p3, l3);
        CHECK (p3[0]->minimum.size() < p1[0]->minimum.size());
        CHECK (l3[0].lufs < l1[0].lufs - 10.0f);
    }

    dir.deleteRecursively();
    if (failures == 0) std::printf ("Engine tests passed.\n");
    else std::printf ("%d engine check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
