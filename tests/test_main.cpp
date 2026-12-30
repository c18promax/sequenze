#include "Click.h"
#include "Jump.h"
#include "Pad.h"
#include "Resampler.h"
#include "Loudness.h"
#include "GridDetect.h"
#include "TapGrid.h"
#include "Tags.h"
#include "Keys.h"
#include "Cues.h"
#include "GuideCues.h"
#include "VoiceCommands.h"
#include "VoiceIntent.h"
#include "Parts.h"
#include "Ltc.h"
#include "Song.h"
#include "TempoMap.h"
#include <algorithm>
#include <cmath>
#include <random>
#include <tuple>
#include <cstdio>
#include <vector>

using namespace pbc;

static int failures = 0;
#define CHECK(cond) do { if (! (cond)) { ++failures; std::printf ("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static bool near (double a, double b, double eps = 1e-6) { return std::fabs (a - b) < eps; }

// ---- TempoMap ----------------------------------------------------------------
static void testTempoMap()
{
    TempoMap t (120.0);
    CHECK (near (t.beatToSeconds (4.0), 2.0));
    CHECK (near (t.barToSeconds (3.0), 6.0));
    CHECK (near (t.secondsToBar (6.0), 3.0));

    CHECK (t.nextBarBoundarySample (0, 48000.0) == 0);
    CHECK (t.nextBarBoundarySample (1, 48000.0) == 96000);
    CHECK (t.nextBarBoundarySample (80000, 48000.0, 24000) == 192000);

    TempoMap off (120.0, {}, 0.5); // first downbeat at 0.5 s
    CHECK (near (off.barToSeconds (1.0), 2.5));
    CHECK (off.nextBarBoundarySample (0, 48000.0) == 24000);

    TempoMap changes (120.0);
    changes.addTempoChange (8.0, 60.0); // beat 8 = 4 s, then 60 bpm
    CHECK (near (changes.beatToSeconds (8.0), 4.0));
    CHECK (near (changes.beatToSeconds (12.0), 8.0));
    CHECK (near (changes.secondsToBeat (8.0), 12.0));

    TempoMap waltz (90.0, { 3, 4 });
    CHECK (near (waltz.beatsPerBar(), 3.0));
    TempoMap six8 (120.0, { 6, 8 });
    CHECK (near (six8.beatsPerBar(), 3.0));
}

// ---- Song structure editing ------------------------------------------------------
static Song makeSong()
{
    Song s;
    s.title = "Test";
    s.tempo = TempoMap (120.0);
    s.sections.push_back ({ "Intro", "I", 0xff00aa88, 0, 8, false });
    s.sections.push_back ({ "Verse 1", "V1", 0xff5544aa, 8, 16, false });
    return s;
}

static void testSong()
{
    Song s = makeSong();
    CHECK (s.totalBars() == 24);
    CHECK (s.sectionIndexAtBar (7) == 0 && s.sectionIndexAtBar (8) == 1 && s.sectionIndexAtBar (24) == -1);

    CHECK (s.splitSectionAtBar (16));
    CHECK (s.sections.size() == 3);
    CHECK (s.sections[1].startBar == 8 && s.sections[1].lengthBars == 8);
    CHECK (s.sections[2].startBar == 16 && s.sections[2].lengthBars == 8);
    CHECK (s.totalBars() == 24);

    CHECK (! s.splitSectionAtBar (16));  // already a boundary
    CHECK (! s.splitSectionAtBar (30));  // outside

    CHECK (s.mergeWithNext (1));
    CHECK (s.sections.size() == 2 && s.sections[1].lengthBars == 16);

    CHECK (s.moveBoundary (0, 6));
    CHECK (s.sections[0].lengthBars == 6 && s.sections[1].startBar == 6 && s.sections[1].lengthBars == 18);
    CHECK (! s.moveBoundary (0, 24));
    CHECK (! s.moveBoundary (0, 0));
    CHECK (! s.mergeWithNext (1));
    CHECK (s.totalBars() == 24);

    Song u = makeSong();
    CHECK (u.sectionStartSample (1, 48000.0) == 768000);
    CHECK (u.sectionIndexAtSample (768000, 48000.0) == 1);
    CHECK (u.sectionIndexAtSample (767999, 48000.0) == 0);
    CHECK (u.isEmpty());
}

static void testJump()
{
    Song s = makeSong();
    auto p = planJump (s, 1, 100000, 48000.0, 24000);
    CHECK (p.valid && p.boundarySample == 192000 && p.targetStartSample == 768000 && p.targetSection == 1);
    CHECK (! planJump (s, 5, 0, 48000.0, 0).valid);
    CHECK (! planJump (s, -1, 0, 48000.0, 0).valid);
}

// ---- LTC -----------------------------------------------------------------------------
static std::vector<Timecode> decodeLtc (const std::vector<float>& s, double sr, LtcRate rate)
{
    const double T = sr / (ltcFramesPerSecond (rate) * 80.0);
    std::vector<size_t> cross;
    for (size_t i = 1; i < s.size(); ++i)
        if ((s[i - 1] > 0.0f) != (s[i] > 0.0f)) cross.push_back (i);

    std::vector<uint8_t> bits;
    for (size_t k = 0; k + 1 < cross.size();)
    {
        const double d = double (cross[k + 1]) - double (cross[k]);
        if (d > 0.75 * T) { bits.push_back (0); k += 1; }
        else
        {
            if (k + 2 >= cross.size()) break;
            const double d2 = double (cross[k + 2]) - double (cross[k + 1]);
            if (d2 > 0.75 * T) { k += 1; continue; } // out of phase: resync
            bits.push_back (1);
            k += 2;
        }
    }

    static const uint8_t sync[16] = { 0,0,1,1, 1,1,1,1, 1,1,1,1, 1,1,0,1 };
    std::vector<Timecode> out;
    for (size_t idx = 64; idx + 16 <= bits.size();)
    {
        bool match = true;
        for (size_t j = 0; j < 16 && match; ++j) match = (bits[idx + j] == sync[j]);
        if (! match) { ++idx; continue; }

        std::array<uint8_t, 80> frame {};
        for (size_t j = 0; j < 80; ++j) frame[j] = bits[idx - 64 + j];
        out.push_back (parseLtcFrameBits (frame));
        idx += 80;
    }
    return out;
}

static void testLtc()
{
    // Drop-frame arithmetic
    CHECK (framesToTimecode (1799, LtcRate::Fps2997Drop) == (Timecode { 0, 0, 59, 29, true }));
    CHECK (framesToTimecode (1800, LtcRate::Fps2997Drop) == (Timecode { 0, 1, 0, 2, true }));
    CHECK (framesToTimecode (17982, LtcRate::Fps2997Drop) == (Timecode { 0, 10, 0, 0, true }));
    for (int64_t n = 0; n < 300000; n += 7)
        CHECK (timecodeToFrames (framesToTimecode (n, LtcRate::Fps2997Drop), LtcRate::Fps2997Drop) == n);
    CHECK (framesToTimecode (25 * 3661, LtcRate::Fps25) == (Timecode { 1, 1, 1, 0, false }));

    // Frame bits: round trip, sync word, even parity
    const LtcRate rates[] = { LtcRate::Fps24, LtcRate::Fps25, LtcRate::Fps2997Drop, LtcRate::Fps30 };
    for (auto r : rates)
    {
        for (int64_t n = 0; n < 6000; n += 3)
        {
            const Timecode tc = framesToTimecode (n + 100000, r);
            const auto bits = buildLtcFrameBits (tc, r);
            CHECK (parseLtcFrameBits (bits) == tc);
            int ones = 0;
            for (auto v : bits) ones += v;
            CHECK (ones % 2 == 0);
            CHECK (bits[64] == 0 && bits[65] == 0 && bits[66] == 1 && bits[78] == 0 && bits[79] == 1);
        }
    }

    // Audio: continuous generation decodes to consecutive frames
    for (auto r : rates)
    {
        const double sr = 48000.0;
        LtcGenerator g;
        g.prepare (sr, r);
        g.locateSeconds (3600.0 + 12.0); // hour offset 01:00:00 + 12 s
        std::vector<float> buf (static_cast<size_t> (sr * 2.0));
        g.render (buf.data(), (int) buf.size());

        const auto frames = decodeLtc (buf, sr, r);
        CHECK (frames.size() >= (size_t) (1.8 * ltcFramesPerSecond (r)));
        for (size_t i = 1; i < frames.size(); ++i)
            CHECK (timecodeToFrames (frames[i], r) == timecodeToFrames (frames[i - 1], r) + 1);
        if (! frames.empty()) CHECK (frames.front().hours == 1);
    }

    // Audio: 29.97 DF across a minute boundary skips frame numbers 00 and 01
    {
        const double sr = 48000.0;
        LtcGenerator g;
        g.prepare (sr, LtcRate::Fps2997Drop);
        g.locateSeconds (59.9);
        std::vector<float> buf (static_cast<size_t> (sr * 1.0));
        g.render (buf.data(), (int) buf.size());
        const auto frames = decodeLtc (buf, sr, LtcRate::Fps2997Drop);
        bool sawBoundary = false;
        for (size_t i = 1; i < frames.size(); ++i)
            if (frames[i - 1] == (Timecode { 0, 0, 59, 29, true }) && frames[i] == (Timecode { 0, 1, 0, 2, true }))
                sawBoundary = true;
        CHECK (sawBoundary);
    }

    // The start of each song: typed, written, given by itself
    {
        Timecode tc;
        CHECK (parseTimecode ("01:02:03:04", tc) && timecodeText (tc) == "01:02:03:04");
        CHECK (parseTimecode ("1:2:3;4", tc) && timecodeText (tc) == "01:02:03:04");
        CHECK (parseTimecode ("23595929", tc) && timecodeText (tc) == "23:59:59:29");
        for (const char* bad : { "", "1:2:3", "24:00:00:00", "01:60:00:00", "01:00:60:00", "01:00:00:30", "ciao", "100:00:00:00", "1:2:3:4:5" }) CHECK (! parseTimecode (bad, tc));
        parseTimecode ("01:01:00:29", tc);
        CHECK (startFrames (tc, LtcRate::Fps25) == 25 * 3660 + 24);
        parseTimecode ("01:01:00:00", tc);
        CHECK (framesToTimecode (startFrames (tc, LtcRate::Fps2997Drop), LtcRate::Fps2997Drop) == (Timecode { 1, 1, 0, 2, true }));

        std::vector<LtcSpan> used;
        std::vector<std::string> given;
        for (int i = 0; i < 700; ++i)
        {
            given.push_back (nextLtcStart (used));
            parseTimecode (given.back(), tc);
            const LtcSpan now { tc.hours * 3600.0 + tc.minutes * 60.0 + tc.seconds, 290.0 };
            if (i < 270) for (const auto& u : used) CHECK (now.start >= u.start + u.length || now.start + now.length <= u.start);
            used.push_back (now);
        }
        CHECK (given[0] == "01:00:00:00" && given[1] == "02:00:00:00" && given[22] == "23:00:00:00");
        CHECK (given[23] == "01:30:00:00" && given[45] == "23:30:00:00" && given[46] == "01:15:00:00");
        std::sort (given.begin(), given.end());
        CHECK (std::adjacent_find (given.begin(), given.end()) == given.end());
        CHECK (nextLtcStart ({ { 3000.0, 1200.0 } }) == "02:00:00:00"); // a song still going on at one o'clock
    }

    // A jump into the middle of a frame: the next whole frame comes exactly when it should
    {
        LtcGenerator g;
        g.prepare (48000.0, LtcRate::Fps25);
        g.locateSeconds (10.03); // 0.75 of frame 250
        std::vector<float> b (48000);
        g.render (b.data(), (int) b.size());
        LtcGenerator whole;
        whole.prepare (48000.0, LtcRate::Fps25);
        whole.locateSeconds (10.04);
        std::vector<float> c (48000 - 480);
        whole.render (c.data(), (int) c.size());
        double same = 0.0, opposite = 0.0; // (the polarity is free)
        for (size_t i = 100; i < c.size(); ++i) { same += std::abs (b[i + 480] - c[i]); opposite += std::abs (b[i + 480] + c[i]); }
        CHECK (std::min (same, opposite) / (double) c.size() < 0.1); // (one sample of rounding at most; code out of place gives 0.5)
    }

    // Audio: a jump (section change) restarts the code at the new position
    {
        const double sr = 48000.0;
        LtcGenerator g;
        g.prepare (sr, LtcRate::Fps25);
        g.locateSeconds (5.0);
        std::vector<float> a (static_cast<size_t> (sr * 2.0));
        g.render (a.data(), (int) a.size());

        g.locateSeconds (10.0);
        std::vector<float> b (static_cast<size_t> (sr * 1.0));
        g.render (b.data(), (int) b.size());

        const auto frames = decodeLtc (b, sr, LtcRate::Fps25);
        CHECK (frames.size() >= 20);
        CHECK (! frames.empty() && frames.front().hours == 0 && frames.front().minutes == 0
               && frames.front().seconds == 10 && frames.front().frames <= 1);
        for (size_t i = 1; i < frames.size(); ++i)
            CHECK (timecodeToFrames (frames[i], LtcRate::Fps25) == timecodeToFrames (frames[i - 1], LtcRate::Fps25) + 1);
    }
}


// ---- Click ---------------------------------------------------------------------------------
static void testClick()
{
    const double sr = 48000.0;
    const int N = 48000;
    TempoMap t (120.0);

    ClickSettings s;
    s.accent = 1.0f; s.quarter = 0.5f; s.eighth = 0.0f; s.sixteenth = 0.0f;

    std::vector<float> whole (N, 0.0f), parts (N, 0.0f);
    ClickGenerator::render (t, s, sr, 0, whole.data(), N);
    for (int off = 0; off < N; off += 480)
        ClickGenerator::render (t, s, sr, off, parts.data() + off, 480);

    double maxDiff = 0.0;
    for (int i = 0; i < N; ++i) maxDiff = std::max (maxDiff, (double) std::fabs (whole[(size_t) i] - parts[(size_t) i]));
    CHECK (maxDiff < 1e-6); // block splitting does not change the result

    // jump-friendly: rendering from an arbitrary start equals the same slice of the whole
    std::vector<float> slice (4000, 0.0f);
    ClickGenerator::render (t, s, sr, 23000, slice.data(), 4000);
    maxDiff = 0.0;
    for (int i = 0; i < 4000; ++i) maxDiff = std::max (maxDiff, (double) std::fabs (whole[(size_t) (23000 + i)] - slice[(size_t) i]));
    CHECK (maxDiff < 1e-6);

    float peakAccent = 0.0f, peakQuarter = 0.0f;
    for (int i = 0; i < 1440; ++i)      peakAccent = std::max (peakAccent, std::fabs (whole[(size_t) i]));
    for (int i = 24000; i < 25440; ++i) peakQuarter = std::max (peakQuarter, std::fabs (whole[(size_t) i]));
    CHECK (peakAccent > 0.6f && peakQuarter > 0.3f && peakAccent > peakQuarter * 1.5f);
    for (int i = 3000; i < 20000; ++i) CHECK (std::fabs (whole[(size_t) i]) < 1e-6f); // silence between clicks

    // all four voices on: 8 clicks per second at 120 bpm (16th grid)
    ClickSettings all; all.accent = all.quarter = all.eighth = all.sixteenth = 1.0f;
    std::vector<float> dense (N, 0.0f);
    ClickGenerator::render (t, all, sr, 0, dense.data(), N);
    int onsets = 0, silentRun = 1000;
    for (int i = 0; i < N; ++i)
    {
        if (std::fabs (dense[(size_t) i]) > 0.01f) { if (silentRun >= 100) ++onsets; silentRun = 0; }
        else ++silentRun;
    }
    CHECK (onsets == 8);
}

// ---- Pad -------------------------------------------------------------------------------------
static void testPad()
{
    // constant buffer: fades in, then wraps seamlessly at full level
    {
        auto buf = std::make_shared<PadBuffer>();
        buf->left.assign (1000, 1.0f);
        buf->right.assign (1000, 1.0f);
        PadMixer pad;
        pad.prepare (48000.0, 0.01); // 480-sample fade
        pad.setGain (1.0f);
        std::vector<float> L (4000, 0.0f), R (4000, 0.0f);
        pad.play (buf);
        pad.process (L.data(), R.data(), 4000);
        CHECK (L[0] < 0.01f);
        for (size_t i = 1; i < 480; ++i) CHECK (L[i] >= L[i - 1]);
        CHECK (near (L[1000], 1.0, 1e-4) && near (R[3999], 1.0, 1e-4));
        CHECK (pad.isActive());

        std::fill (L.begin(), L.end(), 0.0f);
        std::fill (R.begin(), R.end(), 0.0f);
        pad.stop();
        pad.process (L.data(), R.data(), 2000);
        CHECK (near (L[1000], 0.0, 1e-6));
        CHECK (! pad.isActive());
        pad.collectGarbage();
    }

    // loop wrap: sample-accurate position with an instant fade
    {
        auto buf = std::make_shared<PadBuffer>();
        for (int i = 0; i < 1000; ++i) { buf->left.push_back ((float) i / 1000.0f); buf->right.push_back (1.0f - (float) i / 1000.0f); }
        PadMixer pad;
        pad.prepare (48000.0, 1.0 / 48000.0);
        pad.setGain (1.0f);
        std::vector<float> L (2500, 0.0f), R (2500, 0.0f);
        pad.play (buf);
        pad.process (L.data(), R.data(), 2500);
        CHECK (near (L[10], 0.010, 1e-5) && near (L[1010], 0.010, 1e-5) && near (R[2010], 0.99, 1e-5));
    }

    // switching pads cross-fades at equal power: A only on the left, B only on the right, L^2 + R^2 stays 1
    {
        auto a = std::make_shared<PadBuffer>(); a->left.assign (1000, 1.0f); a->right.assign (1000, 0.0f);
        auto b = std::make_shared<PadBuffer>(); b->left.assign (700, 0.0f);  b->right.assign (700, 1.0f);
        PadMixer pad;
        pad.prepare (48000.0, 0.01, 0.01);
        pad.setGain (1.0f);
        std::vector<float> L (2000, 0.0f), R (2000, 0.0f);
        pad.play (a);
        pad.process (L.data(), R.data(), 2000);
        std::fill (L.begin(), L.end(), 0.0f);
        std::fill (R.begin(), R.end(), 0.0f);
        pad.play (b);
        pad.process (L.data(), R.data(), 1000);
        double worst = 0.0;
        for (size_t i = 0; i < 1000; ++i) worst = std::max (worst, std::abs ((double) L[i] * L[i] + (double) R[i] * R[i] - 1.0));
        CHECK (worst < 0.01);
        CHECK (L[100] < 0.99f && R[100] > 0.01f);  // really in the middle of the fade
        CHECK (near (L[999], 0.0, 1e-4) && near (R[999], 1.0, 1e-4));
        pad.process (L.data(), R.data(), 1); // A has been released by now
        CHECK (pad.isActive());
    }
}

// ---- Parts (section names) ---------------------------------------------------------------
static void testParts()
{
    Song s;
    s.tempo = TempoMap (120.0);
    for (int i = 0; i < 4; ++i)
        s.sections.push_back ({ "x", "x", 0xff000000, i * 8, 8, false });

    CHECK (setSectionPart (s, 0, Intro));
    CHECK (setSectionPart (s, 1, Strofa));
    CHECK (setSectionPart (s, 2, Ritornello));
    CHECK (setSectionPart (s, 3, Strofa));
    CHECK (s.sections[0].name == "Intro" && s.sections[0].shortName == "I");
    CHECK (s.sections[1].name == "Strofa 1" && s.sections[1].shortName == "S1");
    CHECK (s.sections[2].name == "Coro" && s.sections[2].shortName == "C");
    CHECK (s.sections[3].name == "Strofa 2" && s.sections[3].shortName == "S2");
    CHECK (s.sections[1].colour == partInfo (Strofa).colour);

    // splitting a part makes two numbered parts, merging brings the plain name back
    CHECK (s.splitSectionAtBar (20));
    CHECK (s.sections[2].name == "Coro 1" && s.sections[3].name == "Coro 2");
    CHECK (s.sections[4].name == "Strofa 2");
    CHECK (s.mergeWithNext (2));
    CHECK (s.sections[2].name == "Coro");
    CHECK (s.sections.size() == 4);

    // changing a part renumbers the others
    CHECK (setSectionPart (s, 3, Bridge));
    CHECK (s.sections[1].name == "Strofa");
    CHECK (! setSectionPart (s, 9, Intro) && ! setSectionPart (s, 0, 99));

    // custom names are left alone
    Song c = makeSong();
    CHECK (c.splitSectionAtBar (16));
    CHECK (c.sections[2].name == "Verse 1 2");

    // first guess for a new song
    const int expected[8] = { Intro, Strofa, Ritornello, Strofa, Ritornello, Bridge, Ritornello, Finale };
    for (int i = 0; i < 8; ++i) CHECK (guessedPartForIndex (i, 8) == expected[i]);
    CHECK (guessedPartForIndex (0, 1) == Intro);
    CHECK (guessedPartForIndex (1, 2) == Strofa);
}

// ---- Resampler ---------------------------------------------------------------------------------
static std::vector<float> resampleAll (const std::vector<float>& in, double srcRate, double dstRate)
{
    SincResampler rs (srcRate / dstRate);
    const int outN = (int) std::floor ((double) in.size() / rs.ratio());
    std::vector<float> out ((size_t) outN);
    // process in odd-sized blocks on purpose: results must not depend on block boundaries
    int done = 0;
    while (done < outN)
    {
        const int n = std::min (777, outN - done);
        int64_t a = 0, b = 0;
        rs.sourceRange (done, n, a, b);
        std::vector<float> chunk ((size_t) (b - a + 1), 0.0f);
        for (int64_t i = a; i <= b; ++i)
            if (i >= 0 && i < (int64_t) in.size()) chunk[(size_t) (i - a)] = in[(size_t) i];
        rs.process (chunk.data(), a, (int64_t) chunk.size(), done, n, out.data() + done);
        done += n;
    }
    return out;
}

// RMS error (dB relative to the signal) between the resampled sine and the ideal sine
static double sineErrorDb (double freq, double srcRate, double dstRate)
{
    const int inN = (int) (srcRate * 1.0);
    std::vector<float> in ((size_t) inN);
    for (int i = 0; i < inN; ++i) in[(size_t) i] = (float) (0.5 * std::sin (2.0 * 3.14159265358979 * freq * i / srcRate));
    const auto out = resampleAll (in, srcRate, dstRate);

    double e = 0.0, s = 0.0;
    for (size_t n = 200; n + 200 < out.size(); ++n)
    {
        const double ideal = 0.5 * std::sin (2.0 * 3.14159265358979 * freq * (double) n / dstRate);
        e += (out[n] - ideal) * (out[n] - ideal);
        s += ideal * ideal;
    }
    return 10.0 * std::log10 (e / s + 1.0e-30);
}

static void testResampler()
{
    // sines come out at the right frequency, phase and level (no latency, no gain error)
    for (double f : { 100.0, 1000.0, 5000.0, 10000.0, 15000.0 })
    {
        const double a = sineErrorDb (f, 44100.0, 48000.0);
        const double b = sineErrorDb (f, 48000.0, 44100.0);
        std::printf ("resampler %6.0f Hz  44.1->48: %6.1f dB   48->44.1: %6.1f dB\n", f, a, b);
        CHECK (a < -85.0);
        CHECK (b < -85.0);
    }
    // near the top of the band the filter may roll off a little, but not much
    CHECK (sineErrorDb (18000.0, 44100.0, 48000.0) < -35.0);
    CHECK (sineErrorDb (18000.0, 48000.0, 44100.0) < -35.0);

    // DC stays DC (also with a long constant input)
    {
        std::vector<float> in (20000, 0.25f);
        const auto out = resampleAll (in, 44100.0, 48000.0);
        for (size_t n = 100; n + 100 < out.size(); n += 37) CHECK (near (out[n], 0.25, 1e-5));
    }

    // timing: an impulse at source sample 1000 lands at output sample 1000 / ratio (zero latency)
    {
        std::vector<float> in (4000, 0.0f);
        in[1000] = 1.0f;
        const auto out = resampleAll (in, 44100.0, 48000.0);
        size_t peak = 0;
        for (size_t n = 0; n < out.size(); ++n) if (std::fabs (out[n]) > std::fabs (out[peak])) peak = n;
        CHECK (near ((double) peak, 1000.0 / (44100.0 / 48000.0), 1.0));
    }

    // frequencies above the destination Nyquist are removed instead of aliasing (96k -> 48k)
    {
        const double a = sineErrorDb (30000.0, 96000.0, 48000.0); // ideal "sine at 30k" does not exist at 48k
        (void) a;
        std::vector<float> in (96000);
        for (size_t i = 0; i < in.size(); ++i) in[i] = (float) (0.5 * std::sin (2.0 * 3.14159265358979 * 30000.0 * (double) i / 96000.0));
        const auto out = resampleAll (in, 96000.0, 48000.0);
        double rms = 0.0;
        for (size_t n = 300; n + 300 < out.size(); ++n) rms += (double) out[n] * out[n];
        rms = std::sqrt (rms / (double) (out.size() - 600));
        const double db = 20.0 * std::log10 (rms / 0.3535 + 1e-30); // relative to the input RMS
        std::printf ("resampler 96k->48k, 30 kHz tone leaks at %.1f dB\n", db);
        CHECK (db < -60.0);
    }

    // exact same output whatever the block split (seeking is free)
    {
        std::vector<float> in (50000);
        for (size_t i = 0; i < in.size(); ++i) in[i] = (float) std::sin ((double) i * 0.05) * 0.4f;
        SincResampler rs (44100.0 / 48000.0);
        int64_t a = 0, b = 0;
        rs.sourceRange (20000, 100, a, b);
        std::vector<float> chunk (in.begin() + a, in.begin() + b + 1), out1 (100);
        rs.process (chunk.data(), a, (int64_t) chunk.size(), 20000, 100, out1.data());
        const auto whole = resampleAll (in, 44100.0, 48000.0);
        for (int i = 0; i < 100; ++i) CHECK (near (out1[(size_t) i], whole[(size_t) (20000 + i)], 1e-6));
    }
}

// ---- Loudness / roles / keys ---------------------------------------------------------------------
static double measureSine (double sr, double dbfs, double freq, double seconds, int ch = 2, double silenceAfter = 0.0)
{
    LoudnessMeter m (sr, ch);
    const double a = std::pow (10.0, dbfs / 20.0);
    const int n = (int) (sr * seconds), z = (int) (sr * silenceAfter);
    std::vector<std::vector<float>> buf ((size_t) ch, std::vector<float> ((size_t) (n + z), 0.0f));
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c) buf[(size_t) c][(size_t) i] = (float) (a * std::sin (2.0 * 3.14159265358979 * freq * i / sr));
    std::vector<const float*> p;
    for (auto& b : buf) p.push_back (b.data());
    for (int pos = 0; pos < n + z; pos += 1000)
    {
        std::vector<const float*> q;
        for (auto* x : p) q.push_back (x + pos);
        m.process (q.data(), std::min (1000, n + z - pos));
    }
    return m.integratedLufs();
}

static void testLoudness()
{
    // EBU Tech 3341 case 1/2: stereo 1 kHz sine at -23 / -33 dBFS reads -23 / -33 LUFS
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const double a = measureSine (sr, -23.0, 1000.0, 20.0), b = measureSine (sr, -33.0, 1000.0, 20.0);
        std::printf ("loudness @%.0f: %.2f  %.2f LUFS\n", sr, a, b);
        CHECK (near (a, -23.0, 0.1));
        CHECK (near (b, -33.0, 0.1));
    }
    // silence is gated away: 20 s of tone + 20 s of silence still reads the tone
    CHECK (near (measureSine (48000.0, -23.0, 1000.0, 20.0, 2, 20.0), -23.0, 0.1));
    CHECK (measureSine (48000.0, -200.0, 1000.0, 5.0) <= -99.0);

    // true peak: a sine at fs/4 with 45 degree phase has sample peaks at 0.707 * amplitude
    {
        const double sr = 48000.0;
        LoudnessMeter m (sr, 1);
        std::vector<float> x (48000);
        for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.5 * std::sin (3.14159265358979 / 2.0 * (double) i + 3.14159265358979 / 4.0));
        const float* p = x.data();
        m.process (&p, (int) x.size());
        std::printf ("true peak %.2f dBTP (sample peak %.2f)\n", m.truePeakDb(), 20.0 * std::log10 (0.5 * 0.70710678));
        CHECK (near (m.truePeakDb(), -6.02, 0.3));
    }

    // leveller gain: reaches the target, but respects the ceiling
    CHECK (near (levellerGainDb (-26.0, -10.0, -18.0, -1.0), 8.0, 1e-6));
    CHECK (near (levellerGainDb (-12.0, -2.0, -18.0, -1.0), -6.0, 1e-6));
    CHECK (near (levellerGainDb (-30.0, -4.0, -18.0, -1.0), 3.0, 1e-6));   // limited by the true peak
    CHECK (near (levellerGainDb (-100.0, -100.0, -18.0, -1.0), 0.0, 1e-6)); // silent stem untouched

    // roles
    CHECK (guessTrackRole ("Click") == TrackRole::Click);
    CHECK (guessTrackRole ("01 - CLICK.wav") == TrackRole::Click);
    CHECK (guessTrackRole ("Guide") == TrackRole::Guide);
    CHECK (guessTrackRole ("Guida_IT") == TrackRole::Guide);
    CHECK (guessTrackRole ("Cues") == TrackRole::Guide);
    CHECK (guessTrackRole ("Drums") == TrackRole::Drums);
    CHECK (guessTrackRole ("Percussion") == TrackRole::Drums);
    CHECK (guessTrackRole ("BGV") == TrackRole::Vocals);
    CHECK (guessTrackRole ("Bass") == TrackRole::Music);
    CHECK (guessTrackRole ("Keys 1") == TrackRole::Music);
    CHECK (guessTrackRole ("Electric Guitar") == TrackRole::Music);
    CHECK (! roleIsTransposed (TrackRole::Drums) && ! roleIsTransposed (TrackRole::Click) && roleIsTransposed (TrackRole::Vocals));

    // keys
    CHECK (transposeKeyName ("D", 2) == "E");
    CHECK (transposeKeyName ("D", 1) == "Eb");
    CHECK (transposeKeyName ("Bb", 1) == "B");
    CHECK (transposeKeyName ("F#m", -1) == "Fm");
    CHECK (transposeKeyName ("C", -1) == "B");
    CHECK (transposeKeyName ("Am", 3) == "Cm");
    CHECK (transposeKeyName ("Gmaj", 5) == "C");
    CHECK (transposeKeyName ("", 2) == " +2");

    // matching files recorded in another key to the original tracks
    {
        const std::vector<std::string> tracks { "Click", "Guide", "Bass - D", "Keys 1 - D", "Keys 2 - D", "EG 1 - D", "Drums" };
        const std::vector<std::string> files { "Drums.wav", "Keys 2 - Eb.wav", "Bass - Eb.wav", "Click.wav", "Guide.wav",
                                               "EG 1 - Eb.wav", "Keys 1 - Eb.wav" };
        const auto m = matchFilesToTracks (tracks, files);
        const std::vector<int> expected { 3, 4, 2, 6, 1, 5, 0 };
        CHECK (m == expected);
        CHECK (normalisedStemName ("03 Bass in F#m.wav") == "bass");
        const auto partial = matchFilesToTracks ({ "Bass", "Pad" }, { "Bass_E.flac" });
        CHECK (partial[0] == 0 && partial[1] == -1);
    }

    // a song uses the version's files where it has them
    {
        Song s;
        s.key = "D";
        s.tracks.resize (2);
        s.tracks[0].file = "bass_D.wav";
        s.tracks[1].file = "click.wav";
        KeyVersion v;
        v.key = "E";
        v.semitones = 2;
        v.files = { "bass_E.flac", "" };
        s.versions.push_back (v);
        CHECK (s.fileForTrack (0) == "bass_D.wav" && s.currentKey() == "D");
        s.activeVersion = 0;
        CHECK (s.fileForTrack (0) == "bass_E.flac" && s.fileForTrack (1) == "click.wav" && s.currentKey() == "E");
    }
    // the same song loaded twice becomes one, with its keys inside
    {
        auto make = [] (const std::string& key, const std::string& folder)
        {
            Song s;
            s.title = "No One Like The Lord"; s.key = key; s.lengthSeconds = 500.0;
            for (const char* n : { "Click", "Bass", "Keys" }) { Track t; t.name = n; t.file = folder + n + ".wav"; s.tracks.push_back (t); }
            return s;
        };
        auto e = make ("E", "/e/"), a = make ("A", "/a/");
        std::swap (a.tracks[1], a.tracks[2]); // another order
        a.artist = "Bethel";
        KeyVersion up; up.key = "B"; up.semitones = 2; up.generated = true; up.files = { "", "/t/Keys.flac", "/t/Bass.flac" };
        a.versions.push_back (up);
        a.activeVersion = 0;
        auto one = e;
        const auto r = mergeKeys (one, a);
        CHECK (r.problem == MergeProblem::None && r.added == 2 && one.versions.size() == 2 && one.artist == "Bethel" && one.activeVersion == -1);
        CHECK (one.versions[0].key == "A" && one.versions[0].files == (std::vector<std::string> { "/a/Click.wav", "/a/Bass.wav", "/a/Keys.wav" }));
        CHECK (one.versions[1].files == (std::vector<std::string> { "/a/Click.wav", "/t/Bass.flac", "/t/Keys.flac" }));
        CHECK (one.versions[1].semitones == -5); // E + 5 = A, + 2 = B: from E, five down
        CHECK (r.map == (std::vector<int> { 0, 1 }));
        CHECK (keyCode (one, -1) == "o" && keyCode (one, 0) == "f:A" && keyCode (one, 1) == "t-5");
        CHECK (versionForCode (one, "t-5") == 1 && versionForCode (one, "t+3") == -2 && keyNameForCode (one, "t+3") == "G");
        CHECK (mergeKeys (one, a).added == 0); // again: nothing new

        // the same multitrack twice, one of them transposed: only the prepared key is new, and click and guide stay ours
        auto twin = e;
        KeyVersion v; v.key = "A"; v.semitones = 5; v.generated = true; v.files = { "", "/t/b.flac", "/t/k.flac" };
        twin.versions.push_back (v);
        auto keep = e;
        const auto q = mergeKeys (keep, twin);
        CHECK (q.added == 1 && keep.versions[0].files[0].empty() && keep.versions[0].semitones == 5 && q.map == (std::vector<int> { -1, 0 }));

        auto live = make ("A", "/l/"); live.lengthSeconds = 487.0;
        CHECK (mergeKeys (keep, live).problem == MergeProblem::Length && keep.versions.size() == 1);
        auto unknown = make ("", "/u/");
        CHECK (mergeKeys (keep, unknown).problem == MergeProblem::Key);
        CHECK (sameTitle ("No One Like The Lord", "no one like the LORD ") && ! sameTitle ("Center", "Gratitude"));
    }
}

// ---- Grid from click / structure from guide ------------------------------------------------------
struct SynthClick
{
    double sr = 44100.0;
    std::vector<float> x;
    std::vector<double> beatTimes;
    unsigned seed = 1;
    float noise() { seed = seed * 1664525u + 1013904223u; return ((float) (seed >> 8) / 16777216.0f - 0.5f); }

    // clicks at the given tempo; accent = higher and louder on beat 1. silentBeats: beat indexes left out
    void build (double seconds, double startAt, double bpm, int bpb, std::vector<std::pair<int, double>> changes = {},
                std::vector<int> silentBeats = {}, float noiseLevel = 0.0f, bool accent = true)
    {
        x.assign ((size_t) (seconds * sr), 0.0f);
        for (auto& v : x) v = noiseLevel * noise();
        double t = startAt, cur = bpm;
        for (int beat = 0; t < seconds - 0.1; ++beat)
        {
            for (auto& c : changes) if (c.first == beat) cur = c.second;
            beatTimes.push_back (t);
            const bool silent = std::find (silentBeats.begin(), silentBeats.end(), beat) != silentBeats.end();
            if (! silent)
            {
                const bool acc = accent && beat % bpb == 0;
                const double f = acc ? 2000.0 : 1200.0, a = acc ? 0.8 : 0.5;
                const size_t s0 = (size_t) std::llround (t * sr);
                for (size_t i = 0; i < (size_t) (0.03 * sr) && s0 + i < x.size(); ++i)
                    x[s0 + i] += (float) (a * std::exp (-(double) i / (0.006 * sr)) * std::sin (2 * 3.14159265358979 * f * i / sr));
            }
            t += 60.0 / cur;
        }
    }
};

static void testGridDetect()
{
    {   // 72 BPM 4/4, bar 1 at 3.270 s, some noise
        SynthClick c; c.build (60.0, 3.27, 72.0, 4, {}, {}, 0.002f);
        const auto on = detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr);
        const auto g = fitGrid (on);
        std::printf ("grid 72: ok %d bpm %.3f bpb %d first %.4f accent %d conf %.2f\n", g.ok, g.bpm, g.beatsPerBar, g.firstDownbeat, g.accentFound, g.confidence);
        CHECK (g.ok && near (g.bpm, 72.0, 0.02) && g.beatsPerBar == 4 && near (g.firstDownbeat, 3.27, 0.002) && g.accentFound);
        CHECK (g.changes.empty());
        const auto t = tempoMapFromGrid (g);
        CHECK (near (t.barToSeconds (10.0), 3.27 + 40.0 * 60.0 / 72.0, 0.01));
    }
    {   // pickup: the click starts on beat 3, so bar 1 is the third click
        SynthClick c; c.build (40.0, 1.0, 128.0, 4);
        // shift accents: rebuild by starting two beats before a downbeat
        SynthClick d; d.sr = 48000.0; d.x.assign ((size_t) (40.0 * d.sr), 0.0f);
        double t = 1.0;
        for (int beat = 2; t < 39.0; ++beat, t += 60.0 / 128.0)
        {
            const bool acc = beat % 4 == 0;
            const size_t s0 = (size_t) std::llround (t * d.sr);
            for (size_t i = 0; i < 1000; ++i)
                d.x[s0 + i] += (float) ((acc ? 0.8 : 0.5) * std::exp (-(double) i / 300.0) * std::sin (2 * 3.14159265358979 * (acc ? 2000.0 : 1200.0) * i / d.sr));
        }
        const auto g = fitGrid (detectClickOnsets (d.x.data(), (int64_t) d.x.size(), d.sr));
        std::printf ("grid pickup: bpm %.3f first %.4f (expected %.4f)\n", g.bpm, g.firstDownbeat, 1.0 + 2 * 60.0 / 128.0);
        CHECK (near (g.bpm, 128.0, 0.03) && near (g.firstDownbeat, 1.0 + 2 * 60.0 / 128.0, 0.002));
    }
    {   // 3/4
        SynthClick c; c.build (40.0, 0.5, 90.0, 3);
        const auto g = fitGrid (detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr));
        std::printf ("grid 3/4: bpb %d bpm %.3f\n", g.beatsPerBar, g.bpm);
        CHECK (g.beatsPerBar == 3 && near (g.bpm, 90.0, 0.03));
    }
    {   // tempo change 120 -> 132 at beat 64 (bar 17), and the click stops for 8 beats (a break)
        std::vector<int> silent; for (int b = 100; b < 108; ++b) silent.push_back (b);
        SynthClick c; c.build (80.0, 2.0, 120.0, 4, { { 64, 132.0 } }, silent);
        const auto g = fitGrid (detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr));
        std::printf ("grid change: bpm %.3f, %d changes", g.bpm, (int) g.changes.size());
        for (auto& ch : g.changes) std::printf (" [beat %.1f -> %.3f]", ch.beat, ch.bpm);
        std::printf ("\n");
        CHECK (near (g.bpm, 120.0, 0.03) && g.changes.size() == 1);
        if (g.changes.size() == 1) CHECK (near (g.changes[0].beat, 64.0, 0.01) && near (g.changes[0].bpm, 132.0, 0.05));
        const auto t = tempoMapFromGrid (g);
        // the beat after the silent break still lands on the grid
        CHECK (near (t.beatToSeconds (110.0), c.beatTimes[110], 0.003));
    }
    // the time signature given at import, 78 in 6/8: a bar lasts 3 quarters whatever the click plays
    for (auto [clicks, chart] : { std::pair<int, double> { 6, 78.0 }, { 6, 0.0 }, { 2, 78.0 }, { 2, 0.0 }, { 3, 78.0 } })
    {
        SynthClick c; c.build (60.0, 1.2, 78.0 * clicks / 3.0, clicks);
        TempoMap t;
        const auto g = fitGridInMeter (detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr), { 6, 8 }, chart, t);
        CHECK (g.ok && near (t.initialBpm(), 78.0, 0.03) && t.timeSignature().numerator == 6 && t.timeSignature().denominator == 8);
        CHECK (near (t.barToSeconds (0.0), 1.2, 0.002) && near (t.barToSeconds (10.0), 1.2 + 10 * 180.0 / 78.0, 0.01));
    }
    {   // the same number meant for the dotted quarter: the click tells (eighths at 234)
        SynthClick c; c.build (40.0, 0.5, 234.0, 6);
        TempoMap t;
        fitGridInMeter (detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr), { 6, 8 }, 78.0, t);
        std::printf ("6/8, eighths at 234, chart says 78: %.1f, bar %.3f s\n", t.initialBpm(), t.barToSeconds (1.0) - t.barToSeconds (0.0));
    }
    {   // 4/4 chosen: as before; 2/4 is no longer turned into 4/4
        SynthClick c; c.build (40.0, 0.5, 100.0, 2);
        TempoMap t;
        fitGridInMeter (detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr), { 2, 4 }, 0.0, t);
        CHECK (near (t.initialBpm(), 100.0, 0.03) && t.timeSignature().numerator == 2 && near (t.barToSeconds (0.0), 0.5, 0.002));
    }
    {   // no accent at all: still the right tempo, bar 1 = first click, flagged
        SynthClick c; c.build (30.0, 0.8, 100.0, 4, {}, {}, 0.0f, false);
        const auto g = fitGrid (detectClickOnsets (c.x.data(), (int64_t) c.x.size(), c.sr));
        CHECK (g.ok && near (g.bpm, 100.0, 0.03) && ! g.accentFound && near (g.firstDownbeat, 0.8, 0.002));
    }
    {   // silence / not a click
        std::vector<float> z (44100 * 5, 0.0f);
        CHECK (! fitGrid (detectClickOnsets (z.data(), (int64_t) z.size(), 44100.0)).ok);
    }
}

static void testCues()
{
    CHECK (partFromCue ("Chorus,") == Ritornello && partFromCue ("VERSE") == Strofa && partFromCue ("strofa") == Strofa);
    CHECK (partFromCue ("pre", "chorus") == PreRitornello && partFromCue ("Pre-Chorus") == PreRitornello);
    CHECK (partFromCue ("Bridge.") == Bridge && partFromCue ("ritornello") == Ritornello && partFromCue ("coro") == Ritornello && partFromCue ("pre", "coro") == PreRitornello && partFromCue ("tag") == Tag);
    CHECK (partFromCue ("Refrain") == Refrain && partFromCue ("post", "chorus") == PostChorus && partFromCue ("Outro") == Outro
           && partFromCue ("Instrumental") == Instrumental && partFromCue ("Acapella") == Acapella && partFromCue ("Exhortation") == Exhortation);
    CHECK (partFromCue ("two") == -1 && partFromCue ("build") == -1 && partFromCue ("all") == -1);

    // 4/4 at 60 BPM, bar 1 at 4 s: bar n starts at 4 + 4n seconds. Count-in clicks in bar -1.
    Song s;
    s.tempo = TempoMap (60.0, { 4, 4 }, 4.0);
    s.lengthSeconds = 4.0 + 4.0 * 40.0;
    auto at = [] (int bar, double beat) { return 4.0 + 4.0 * bar + beat; }; // beat 0..3 inside the bar
    std::vector<SpokenPhrase> p;
    std::vector<std::string> t;
    auto say = [&] (const char* text, double start, double end, double last = -1.0) { p.push_back ({ start, end, last < 0.0 ? start : last }); t.push_back (text); };
    say ("Intro.", at (-1, 2.0), at (-1, 2.5));                       // intro called in the count-in bar
    say ("Build. Build. Build.", at (3, 0), at (3, 0.5));             // not a part
    say (" Verse one.", at (7, 2.1), at (7, 2.9));
    say ("Pre chorus.", at (15, 2.0), at (15, 2.6));
    say ("Chorus, chorus!", at (19, 3.0), at (19, 3.9));
    say ("Verse. Two, three, four.", at (27, 0.0), at (27, 3.4), at (27, 3.0));
    say ("Two. Two. Two. Two.", at (30, 0.0), at (30, 0.4));          // one word repeated by the recognition: not a count
    say ("Chorus", at (35, 3.3), at (35, 3.8));                       // late cue
    say ("Ending", at (37, 2.0), at (37, 2.5));
    const auto marks = cueMarksFromPhrases (p, t, s.tempo);
    std::printf ("cues:");
    for (auto& m : marks) std::printf (" %s@%d", partInfo (m.part).name, m.bar);
    std::printf ("\n");
    CHECK (marks.size() == 7);
    if (marks.size() == 7)
    {
        CHECK (marks[0].bar == 0 && marks[0].part == Intro);
        CHECK (marks[1].bar == 8 && marks[1].part == Strofa);
        CHECK (marks[2].bar == 16 && marks[2].part == PreRitornello);
        CHECK (marks[3].bar == 20 && marks[3].part == Ritornello);
        CHECK (marks[4].bar == 28);
        CHECK (marks[5].bar == 36 && marks[5].part == Ritornello);
        CHECK (marks[6].bar == 38 && marks[6].part == Finale);
    }
    {
        // counted in: the count-in ends where the intro starts; a name not understood still makes its part
        const auto m = cueMarksFromPhrases ({ { at (-1, 0), at (-1, 3.4), at (-1, 3) }, { at (7, 0), at (7, 3.4), at (7, 3) }, { at (15, 0), at (15, 3.4), at (15, 3) } },
                                            { "One, two, three, four.", "Verse, 2, 3, 4.", "Corals, 2-3-4." }, s.tempo);
        CHECK (m.size() == 3);
        if (m.size() == 3)
            CHECK (m[0].bar == 0 && m[0].part == Intro && m[1].bar == 8 && m[1].part == Strofa && m[2].bar == 16 && m[2].part == -1);
        Song u = s;
        CHECK (applyCueStructure (u, m) && u.sections.size() == 4 && u.sections[0].part == CountIn && u.sections[3].name == "Parte 1");
        int counts = 0;
        CHECK (partFromPhrase ("Accapella.", counts) == Acapella && counts == 0);
        for (const char* no : { "Build it up", "All in", "Drums in", "Softly", "Bring it down", "Last time", "Keep going", "Everybody", "Hold back", "Final time", "Worship", "Stop" })
            CHECK (partFromPhrase (no, counts) == -1);
        CHECK (partFromPhrase ("Stova.", counts) == Strofa && partFromPhrase ("Pre-corro, due", counts) == PreRitornello);
        CHECK (partFromPhrase ("Pre-coro, due, tre, quattro", counts) == PreRitornello && counts == 3);
    }
    {
        // three bursts, the last two close: two phrases, whatever the noise under them
        std::vector<float> x (48000 * 6);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const double sec = (double) i / 48000.0;
            const bool on = (sec >= 1.0 && sec < 1.4) || (sec >= 3.0 && sec < 3.5) || (sec >= 3.8 && sec < 4.1);
            x[i] = (on ? 0.3f : 0.001f) * (float) std::sin (0.05 * (double) i);
        }
        const auto f = findPhrases (x.data(), (int64_t) x.size(), 48000.0);
        CHECK (f.size() == 2);
        if (f.size() == 2)
            CHECK (near (f[0].start, 1.0, 0.02) && near (f[1].start, 3.0, 0.02) && near (f[1].lastWord, 3.8, 0.02) && near (f[1].end, 4.1, 0.02));
        std::vector<float> silence (48000, 0.0f);
        CHECK (findPhrases (silence.data(), 48000, 48000.0).empty() && findPhrases (silence.data(), 0, 48000.0).empty());
    }
    CHECK (applyCueStructure (s, marks));
    std::printf ("structure:");
    for (auto& sc : s.sections) std::printf (" %s[%d,%d)", sc.name.c_str(), sc.startBar, sc.endBar());
    std::printf ("\n");
    CHECK (s.sections.front().part == CountIn && s.sections.front().startBar == -1);
    CHECK (s.sections[1].name == "Intro" && s.sections[2].name == "Strofa 1" && s.sections[5].name == "Strofa 2");
    CHECK (s.sections.back().name == "Finale" && s.sections.back().endBar() == 40);

    // removing sections: bars go to the previous one, the first one gives them to the next
    {
        Song r = s;
        const size_t n = r.sections.size();
        const int strofa2 = 5; // "Strofa 2" -> its bars join the ritornello before it
        const int endBefore = r.sections[(size_t) strofa2].endBar();
        CHECK (r.removeSection (strofa2) && r.sections.size() == n - 1 && r.sections[(size_t) strofa2 - 1].endBar() == endBefore);
        CHECK (r.removeSection (0) && r.sections[0].startBar == -1 && r.sections[0].name == "Intro");
        CHECK (! Song().removeSection (0));
    }

    {
        // bar 1 a few hundredths after the start of the file: no empty bar 0
        Song q;
        q.tracks.push_back ({});
        q.tempo = TempoMap (80.0, { 4, 4 }, 0.021);
        q.lengthSeconds = 60.0;
        Section a, b; a.startBar = -1; a.lengthBars = 4; b.startBar = 3; b.lengthBars = 17;
        q.sections = { a, b };
        CHECK (q.firstAudioBar() == 0);
        CHECK (q.dropEmptyFirstBar() && q.sections.size() == 2 && q.sections[0].startBar == 0 && q.sections[0].lengthBars == 3 && q.sections[1].startBar == 3);
        CHECK (! q.dropEmptyFirstBar());
        a.lengthBars = 1; b.startBar = 0;
        q.sections = { a, b };
        CHECK (q.dropEmptyFirstBar() && q.sections.size() == 1 && q.sections[0].startBar == 0);
        q.tempo.setFirstBarSeconds (0.4); // a real pick-up stays
        CHECK (q.firstAudioBar() == -1);
        q.sections = { a, b };
        CHECK (! q.dropEmptyFirstBar());
    }

    // fitting sections after moving bar 1
    s.tempo.setFirstBarSeconds (12.0); // two bars later: the file now starts at bar -3
    s.fitSectionsToAudio();
    CHECK (s.sections.front().startBar == -3 && s.sections.back().endBar() == 38);
}

static void testArrangement()
{
    Song s;
    s.tempo = TempoMap (120.0, { 4, 4 }, 0.0); // 2 s per bar
    for (int i = 0; i < 4; ++i) { Section sc; sc.startBar = i * 8; sc.lengthBars = 8; s.sections.push_back (sc); }
    setSectionPart (s, 0, Intro); setSectionPart (s, 1, Strofa); setSectionPart (s, 2, Ritornello); setSectionPart (s, 3, Finale);
    s.ensureSectionIds();
    CHECK (s.playOrder() == std::vector<int> ({ 0, 1, 2, 3 }));

    // duplicate the chorus, drop the verse
    auto& a = s.editableArrangement();
    CHECK (s.activeArrangement == 0 && a.name == "Arrangiamento 1");
    const int chorus = s.sections[2].id, verse = s.sections[1].id;
    a.blocks.insert (a.blocks.begin() + 3, chorus);
    a.blocks.erase (std::find (a.blocks.begin(), a.blocks.end(), verse));
    CHECK (s.playOrder() == std::vector<int> ({ 0, 2, 2, 3 }));

    const auto blocks = buildPlayBlocks (s, 1000.0);
    CHECK (blocks.size() == 4 && blocks[1].start == 32000 && blocks[1].end == 48000 && blocks[2].start == 32000);
    CHECK (near (arrangedRemainingSeconds (blocks, 1, 40000, 1000.0), 8.0 + 16.0 + 16.0, 1e-9));

    // splitting the chorus splits every copy of it
    CHECK (s.splitSectionAtBar (20));
    CHECK (s.playOrder() == std::vector<int> ({ 0, 2, 3, 2, 3, 4 }));
    // merging it back
    CHECK (s.mergeWithNext (2));
    CHECK (s.playOrder() == std::vector<int> ({ 0, 2, 2, 3 }));
    // removing the intro section: gone from the arrangement too
    CHECK (s.removeSection (0));
    CHECK (s.playOrder() == std::vector<int> ({ 1, 1, 2 }));
    // "Originale" still plays everything
    s.activeArrangement = -1;
    CHECK (s.playOrder() == std::vector<int> ({ 0, 1, 2 }));
}

static void testGuideCues()
{
    const auto v = parseCueFileName ("Verse.wav"), v2 = parseCueFileName ("Strofa 2.mp3"), c = parseCueFileName ("Coro.wav");
    const auto pc = parseCueFileName ("Pre Chorus.wav"), one = parseCueFileName ("1.wav"), three = parseCueFileName ("Tre.wav");
    const auto junk = parseCueFileName ("note.txt"), cnt = parseCueFileName ("Count 4.wav");
    CHECK (v.part == Strofa && v.number == 0 && v2.part == Strofa && v2.number == 2 && c.part == Ritornello);
    {
        const auto a = parseCueFileName ("English_Female_-_Pre_Chorus_3.wav"), b = parseCueFileName ("English_Female_-_Post_Chorus.wav");
        const auto c7 = parseCueFileName ("English_Female_-_7.wav"), v6 = parseCueFileName ("English_Female_-_Verse_6.wav");
        CHECK (a.part == PreRitornello && a.number == 3 && b.part == PostChorus && b.number == 0 && c7.count == 7 && v6.part == Strofa && v6.number == 6);
    }
    CHECK (pc.part == PreRitornello && one.count == 1 && one.part < 0 && three.count == 3 && ! junk.valid() && cnt.count == 4);

    std::vector<CueFileInfo> kit { v, v2, c, pc, one, parseCueFileName ("2.wav"), three, parseCueFileName ("4.wav"),
                                   parseCueFileName ("Intro.wav"), parseCueFileName ("Bridge.wav") };
    CHECK (findCue (kit, Strofa, 2) == 1 && findCue (kit, Strofa, 1) == 0 && findCue (kit, Strofa, 3) == 0);
    CHECK (findCue (kit, Finale, 0) == -1 && findCount (kit, 3) == 6);

    Song s;
    s.tempo = TempoMap (120.0, { 4, 4 }, 2.0); // 2 s per bar, bar 0 at 2 s: count-in is bar -1
    auto add = [&] (int start, int len, int part) { Section sc; sc.startBar = start; sc.lengthBars = len; s.sections.push_back (sc); setSectionPart (s, (int) s.sections.size() - 1, part); };
    add (-1, 1, CountIn); add (0, 4, Intro); add (4, 8, Strofa); add (12, 8, Ritornello); add (20, 8, Strofa);
    const auto blocks = buildPlayBlocks (s, 1000.0);

    // count-in: 1 2 3 4 on the beats of its only bar
    auto ev = guideEventsForBlock (s, blocks, 0, 1, kit, 1000.0);
    CHECK (ev.size() == 4 && ev[0].sample == 0 && ev[1].sample == 500 && ev[3].sample == 1500 && ev[0].cue == 4 && ev[3].cue == 7);
    // intro -> "Verse" (no "Strofa 1" file: the generic one) on the first beat of the intro's last bar (bar 3 = 8 s)
    ev = guideEventsForBlock (s, blocks, 1, 2, kit, 1000.0);
    CHECK (ev.size() == 1 && ev[0].sample == 8000 && ev[0].cue == 0);
    // chorus -> "Strofa 2" file
    ev = guideEventsForBlock (s, blocks, 3, 4, kit, 1000.0);
    CHECK (ev.size() == 1 && ev[0].cue == 1 && ev[0].sample == 2000 + 19 * 2000);
    // looped chorus announces the chorus again; end of the song: nothing
    ev = guideEventsForBlock (s, blocks, 3, 3, kit, 1000.0);
    CHECK (ev.size() == 1 && ev[0].cue == 2);
    CHECK (guideEventsForBlock (s, blocks, 4, -1, kit, 1000.0).empty());
}

static void testEmptySongEditing()
{
    pbc::Song s;
    s.tempo = pbc::TempoMap (100.0);
    auto add = [&] (int start, int len, int part) { pbc::Section sc; sc.startBar = start; sc.lengthBars = len; s.sections.push_back (sc); pbc::setSectionPart (s, (int) s.sections.size() - 1, part); };
    add (-1, 1, pbc::CountIn); add (0, 8, pbc::Intro); add (8, 8, pbc::Strofa); add (16, 8, pbc::Ritornello);
    s.ensureSectionIds();
    auto& a = s.editableArrangement();
    a.blocks = { s.sections[0].id, s.sections[1].id, s.sections[2].id, s.sections[3].id, s.sections[2].id };
    // intro of 4: the parts after it move back
    CHECK (s.setSectionLength (1, 4));
    CHECK (s.sections[2].startBar == 4 && s.sections[3].startBar == 12 && s.sections[3].endBar() == 20);
    // delete the verse: the chorus closes the gap, the verse leaves the arrangement
    const int verse = s.sections[2].id;
    CHECK (s.deleteSectionRipple (2));
    CHECK (s.sections.size() == 3 && s.sections[2].startBar == 4 && s.sections[2].lengthBars == 8);
    CHECK (std::find (s.arrangements[0].blocks.begin(), s.arrangements[0].blocks.end(), verse) == s.arrangements[0].blocks.end());
    CHECK (s.arrangements[0].blocks.size() == 3);
    // the count-in goes without moving bar 1
    CHECK (s.deleteSectionRipple (0));
    CHECK (s.sections[0].startBar == 0);
}

static void testHalveTempo()
{
    // like "Spirito Santo": a click in eighths read as 128, parts on the odd (half) bars
    pbc::Song s;
    s.tempo = pbc::TempoMap (128.0, { 4, 4 }, 1.8407);
    const double L = 1.875;
    auto add = [&] (int start, int len) { pbc::Section sc; sc.startBar = start; sc.lengthBars = len; s.sections.push_back (sc); };
    add (-1, 8); add (7, 8); add (15, 8); add (23, 15); add (38, 17); add (55, 16);
    std::vector<double> before;
    for (auto& sc : s.sections) before.push_back (s.tempo.barToSeconds (sc.startBar));
    s.halveTempo();
    CHECK (near (s.tempo.initialBpm(), 64.0));
    CHECK (s.sections[0].startBar == -1 && s.sections[0].lengthBars == 4);   // count-in: 4 real bars
    CHECK (s.sections[1].startBar == 3 && s.sections[1].lengthBars == 4);
    CHECK (s.sections[3].lengthBars == 8);                                   // 15 half bars -> 8 (end rounded up)
    for (size_t i = 0; i < s.sections.size(); ++i)
        if (i != 4) CHECK (std::abs (s.tempo.barToSeconds (s.sections[i].startBar) - before[i]) < 1e-6); // same place in the audio
    CHECK (std::abs (s.tempo.barToSeconds (s.sections[4].startBar) - (before[4] + L)) < 1e-6);         // the odd one: next downbeat
    for (size_t i = 0; i + 1 < s.sections.size(); ++i) CHECK (s.sections[i].endBar() == s.sections[i + 1].startBar);
    // and back
    pbc::Song d = s;
    d.doubleTempo();
    CHECK (near (d.tempo.initialBpm(), 128.0) && d.sections[1].lengthBars == 8);
}

static void testSeamlessPad()
{
    // a 40 s pad: 4 s swell, steady noise-like texture, 6 s fade out
    const double sr = 48000.0;
    const size_t n = (size_t) (40.0 * sr);
    std::vector<float> l (n), r (n);
    uint32_t seed = 1;
    auto rnd = [&seed] { seed = seed * 1664525u + 1013904223u; return (float) ((seed >> 8) & 0xffff) / 32768.0f - 1.0f; };
    float lp = 0.0f, rp = 0.0f;
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double env = t < 4.0 ? t / 4.0 : (t > 34.0 ? (40.0 - t) / 6.0 : 1.0);
        lp = 0.995f * lp + 0.005f * rnd(); rp = 0.995f * rp + 0.005f * rnd(); // smooth, pad-like
        l[i] = (float) (env * lp * 8.0); r[i] = (float) (env * rp * 8.0);
    }
    CHECK (pbc::makeSeamlessLoop (l, r, sr));
    const size_t m = l.size();
    CHECK (m > (size_t) (20.0 * sr) && m < (size_t) (32.0 * sr));
    // the level just before and after the wrap = the level in the middle (no dip, no swell)
    auto level = [&] (size_t from, size_t len) { double a = 0; for (size_t i = 0; i < len; ++i) { const float x = l[(from + i) % m]; a += x * x; } return std::sqrt (a / len); };
    const size_t w = (size_t) (0.5 * sr);
    const double mid = level (m / 2, w), atWrap = level (m - w / 2, w);
    std::printf ("seamless pad: %.1f s loop, level mid %.4f, across the wrap %.4f (%.1f dB), jump at wrap %.4f\n",
                 m / sr, mid, atWrap, 20.0 * std::log10 (atWrap / mid), std::abs (l[m - 1] - l[0]));
    CHECK (std::abs (20.0 * std::log10 (atWrap / mid)) < 2.0);
    CHECK (std::abs (l[m - 1] - l[0]) < 0.05f); // no click
}

static void testRemoveTrack()
{
    pbc::Song s;
    for (auto n : { "Click", "Guida", "Center F", "KEYS" }) { pbc::Track t; t.name = n; t.file = std::string (n) + ".wav"; s.tracks.push_back (t); }
    pbc::KeyVersion v; v.key = "G"; v.files = { "c.flac", "g.flac", "mix.flac", "k.flac" }; s.versions.push_back (v);
    CHECK (s.removeTrack (2));
    CHECK (s.tracks.size() == 3 && s.tracks[2].name == "KEYS");
    CHECK (s.versions[0].files.size() == 3 && s.versions[0].files[2] == "k.flac");
    CHECK (! s.removeTrack (7));
    // KEYS to the front, then back
    CHECK (s.moveTrack (2, 0));
    CHECK (s.tracks[0].name == "KEYS" && s.tracks[1].name == "Click" && s.versions[0].files[0] == "k.flac");
    CHECK (s.moveTrack (0, 2) && s.tracks[2].name == "KEYS" && s.versions[0].files[2] == "k.flac");
    CHECK (! s.moveTrack (0, 9));
}

static void testAccentEveryTwo()
{
    std::vector<pbc::ClickOnset> on;
    for (int i = 0; i < 64; ++i)
    {
        pbc::ClickOnset c;
        c.time = 0.5 + i * 60.0 / 66.0;
        c.peak = i % 2 == 0 ? 1.0f : 0.5f;
        c.brightness = i % 2 == 0 ? 3000.0f : 2000.0f;
        on.push_back (c);
    }
    const auto g = pbc::fitGrid (on);
    std::printf ("grid accent every 2 beats: bpb %d first %.3f\n", g.beatsPerBar, g.firstDownbeat);
    CHECK (g.ok && g.beatsPerBar == 4 && near (g.firstDownbeat, 0.5, 1e-3));
}

static void testSetMeter()
{
    // like "Center": a 66 BPM song read as 2/4 -> 4/4, parts every 16 half-bars, count-in 4 half-bars
    pbc::Song s;
    s.tempo = pbc::TempoMap (66.0, { 2, 4 }, 0.0);
    auto add = [&] (int start, int len) { pbc::Section sc; sc.startBar = start; sc.lengthBars = len; s.sections.push_back (sc); };
    add (0, 4); add (4, 16); add (20, 16); add (36, 14); add (50, 16);
    std::vector<double> before;
    for (auto& sc : s.sections) before.push_back (s.tempo.barToSeconds (sc.startBar));
    s.setMeter (4, 4);
    CHECK (s.tempo.timeSignature().numerator == 4 && near (s.tempo.initialBpm(), 66.0));
    CHECK (s.sections[0].startBar == 0 && s.sections[0].lengthBars == 2 && s.sections[1].lengthBars == 8);
    CHECK (s.sections[3].lengthBars == 7);
    for (size_t i = 0; i < s.sections.size(); ++i)
        CHECK (std::abs (s.tempo.barToSeconds (s.sections[i].startBar) - before[i]) < 1e-6);
    // parts on odd half-bars: bar 1 moves one 2/4 bar later
    pbc::Song o;
    o.tempo = pbc::TempoMap (66.0, { 2, 4 }, 0.0);
    o.sections.clear();
    { pbc::Section a; a.startBar = 1; a.lengthBars = 8; o.sections.push_back (a); pbc::Section b; b.startBar = 9; b.lengthBars = 8; o.sections.push_back (b); }
    const double t1 = o.tempo.barToSeconds (1), t2 = o.tempo.barToSeconds (9);
    o.setMeter (4, 4);
    CHECK (std::abs (o.tempo.barToSeconds (o.sections[0].startBar) - t1) < 1e-6 && std::abs (o.tempo.barToSeconds (o.sections[1].startBar) - t2) < 1e-6);
    // 4/4 -> 3/4 keeps times too where possible, never shorter than a bar
    pbc::Song w = s;
    w.setMeter (3, 4);
    CHECK (w.tempo.timeSignature().numerator == 3);
    for (const auto& sc : w.sections) CHECK (sc.lengthBars >= 1);
}

static void testCompoundClick()
{
    // 72 BPM in quarters, 6/8: a bar of 2.5 s, six eighths, the strong one on 1, a medium one on 4
    const double sr = 48000.0;
    auto level = [sr] (const TempoMap& t, const ClickSettings& cs, double at)
    {
        std::vector<float> v (240000, 0.0f);
        ClickGenerator::render (t, cs, sr, 0, v.data(), (int) v.size());
        float m = 0.0f;
        for (size_t i = (size_t) std::lround (at * sr); i < (size_t) ((at + 0.03) * sr); ++i) m = std::max (m, std::fabs (v[i]));
        return m;
    };
    ClickSettings cs; cs.sound = ClickBeep;
    const double e = 60.0 / 72.0 / 2.0;
    const TempoMap six (72.0, { 6, 8 }, 0.0);
    for (int bar = 0; bar < 2; ++bar)
    {
        const double b = bar * 2.5;
        const float one = level (six, cs, b), four = level (six, cs, b + 3 * e);
        CHECK (one > four * 1.2f);
        for (int k : { 1, 2, 4, 5 })
            CHECK (level (six, cs, b + k * e) > 0.05f && level (six, cs, b + k * e) < four * 0.8f);
    }
    const TempoMap two (72.0, { 6, 8, true }, 0.0); // in 2: only 1 and 4
    CHECK (level (two, cs, 0.0) > level (two, cs, 3 * e) && level (two, cs, 3 * e) > 0.2f);
    for (int k : { 1, 2, 4, 5 }) CHECK (level (two, cs, k * e) < 1e-3f);
    const TempoMap seven (120.0, { 7, 8 }, 0.0); // every bar starts strong, also the odd ones
    CHECK (level (seven, cs, 1.75) > level (seven, cs, 1.5) * 1.2f && level (seven, cs, 1.5) > 0.2f);
    const TempoMap waltz (72.0, { 3, 4 }, 0.0);
    CHECK (level (waltz, cs, e) < 1e-3f && level (waltz, cs, 2 * e) > 0.2f);
    const TimeSignature inSix { 6, 8 }, inTwo { 6, 8, true };
    CHECK (near (inSix.countLength(), 0.5) && inSix.counts() == 6);
    CHECK (near (inTwo.countLength(), 1.5) && inTwo.counts() == 2);

    // 4/4 -> 6/8: bar 1 stays, the parts stay in time (to the nearest bar)
    Song s;
    s.tempo = TempoMap (72.0, { 4, 4 }, 0.066);
    auto add = [&] (int a, int l) { Section x; x.startBar = a; x.lengthBars = l; s.sections.push_back (x); };
    add (0, 1); add (1, 2); add (3, 16); add (19, 8);
    const auto was = s;
    s.setMeter (6, 8);
    CHECK (near (s.tempo.firstBarSeconds(), 0.066) && s.tempo.timeSignature().denominator == 8);
    for (size_t i = 0; i < s.sections.size(); ++i)
    {
        CHECK (std::abs (s.tempo.barToSeconds (s.sections[i].startBar) - was.tempo.barToSeconds (was.sections[i].startBar)) < 1.3);
        if (i > 0) CHECK (s.sections[i].startBar == s.sections[i - 1].endBar());
    }
}

static void testTapGrid()
{
    std::mt19937 rng (7);
    std::normal_distribution<double> hand (-0.015, 0.022); // people tap early, and not exactly
    std::uniform_real_distribution<float> noise (-1.0f, 1.0f);
    const double sr = 48000.0;
    int good = 0, total = 0;
    double worstBpm = 0.0, worstAt = 0.0;
    for (auto [bpm, ts, first] : { std::tuple<double, TimeSignature, double> { 72.0, { 6, 8 }, 0.41 }, { 108.0, { 6, 8 }, 1.93 },
                                   { 66.0, { 4, 4 }, 0.2 }, { 128.5, { 4, 4 }, 0.73 }, { 90.0, { 3, 4 }, 0.0 } })
        for (int from : { 2, 10 })
        {
            // percussion from bar 4 on (some eighths left out), a pad, some noise
            const TempoMap t (bpm, ts, first);
            const int parts = ts.denominator == 8 ? ts.numerator : ts.numerator * 2;
            const double len = 100.0;
            std::vector<float> perc ((size_t) (len * sr), 0.0f), pad (perc.size());
            for (size_t i = 0; i < pad.size(); ++i) pad[i] = 0.2f * (float) std::sin (0.02 * (double) i) * (float) (0.6 + 0.4 * std::sin ((double) i / sr)) + 0.002f * noise (rng);
            for (int e = 4 * parts; ; ++e)
            {
                const double at = t.barToSeconds ((double) e / parts);
                if (at > len - 1.0) break;
                const bool strong = e % parts == 0;
                if (! strong && rng() % 10 < 4) continue;
                const float a = strong ? 0.5f : 0.15f + 0.02f * (float) (rng() % 10);
                const auto s = (size_t) std::lround (at * sr);
                for (size_t i = 0; i < 4000; ++i) perc[s + i] += a * noise (rng) * std::exp (-(float) i / 900.0f);
            }
            HitFinder f;
            for (auto [v, w] : { std::pair<std::vector<float>*, float> { &perc, 1.0f }, { &pad, 0.4f } })
            {
                HitFinder::Track tr (sr);
                for (size_t i = 0; i < v->size(); i += 4096) tr.process (v->data() + i, (int) std::min<size_t> (4096, v->size() - i));
                f.add (tr, w);
            }
            const auto hits = f.hits();
            std::vector<double> taps;
            for (int b = 0; b < 8; ++b)
                if (b != 5) taps.push_back (t.barToSeconds (from + b) + hand (rng)); // one missed
            const auto g = fitTaps (taps, ts, hits, len);
            const double at = t.secondsToBar (g.downbeat);
            const double off = (at - std::round (at)) * (t.barToSeconds (1.0) - t.barToSeconds (0.0));
            ++total;
            good += g.ok && g.refined && near (g.bpm, bpm, 0.005) && std::abs (off) < 0.005 ? 1 : 0;
            worstBpm = std::max (worstBpm, std::abs (g.bpm - bpm));
            worstAt = std::max (worstAt, std::abs (off));
            // no hits at all: the taps alone, near enough to be corrected by ear
            const auto h = fitTaps (taps, ts, {}, len);
            CHECK (h.ok && ! h.refined && std::abs (h.bpm - bpm) < 1.5 && std::abs (h.downbeat - t.barToSeconds (from)) < 0.08);
            std::printf ("taps %.1f %d/%d: %zu hits, bpm %.3f off %.1f ms; alone %.2f\n", bpm, ts.numerator, ts.denominator, hits.size(), g.bpm, off * 1000.0, h.bpm);
        }
    CHECK (good == total);
    CHECK ((! fitTaps ({ 1.0, 3.5 }, { 4, 4 }, {}, 100.0).ok));                  // too few
    CHECK ((! fitTaps ({ 1.0, 3.5, 4.6, 8.3, 9.0 }, { 4, 4 }, {}, 100.0).ok));   // not steady
    // hits at random: no false certainty
    std::vector<Hit> random;
    std::uniform_real_distribution<double> any (0.0, 100.0);
    for (int i = 0; i < 400; ++i) random.push_back ({ any (rng), 0.5f });
    std::sort (random.begin(), random.end(), [] (const Hit& a, const Hit& b) { return a.time < b.time; });
    const auto r = fitTaps ({ 10.0, 12.5, 15.01, 17.5, 20.0 }, { 6, 8 }, random, 100.0);
    CHECK (r.ok && ! r.refined && near (r.bpm, 72.0, 0.5));
}

static void testLoops()
{
    int bars = 0;
    CHECK (near (guessLoopBpm (2.0, 120.0, "Shaker.wav", 4, bars), 120.0, 1e-9) && bars == 1);
    CHECK (near (guessLoopBpm (8.0, 118.0, "Tamb.wav", 4, bars), 120.0, 1e-9) && bars == 4);     // 4 bars at 120
    CHECK (near (guessLoopBpm (5.0, 70.0, "Perc 96bpm.wav", 4, bars), 96.0, 1e-9) && bars == 2); // name wins
    CHECK (near (guessLoopBpm (4.0, 64.0, "x.wav", 4, bars), 60.0, 1e-9) && bars == 1);

    Song s;
    s.loopLanes.resize (3);
    Section a; a.loopMask = 0b101; s.sections.push_back (a);
    s.removeLoopLane (1);
    CHECK (s.loopLanes.size() == 2 && s.sections[0].loopMask == 0b11);
    s.removeLoopLane (0);
    CHECK (s.sections[0].loopMask == 0b1);
}

static void testClickSounds()
{
    const TempoMap t (120.0, { 4, 4 }, 0.0); // a beat every 0.5 s
    const double sr = 48000.0;
    for (int sound = 0; sound < clickSoundCount; ++sound)
    {
        ClickSettings cs;
        cs.sound = sound;
        std::vector<float> whole (96000, 0.0f), split (96000, 0.0f);
        ClickGenerator::render (t, cs, sr, 0, whole.data(), 96000);
        for (int pos = 0; pos < 96000; pos += 333) // any block split gives the same samples
            ClickGenerator::render (t, cs, sr, pos, split.data() + pos, std::min (333, 96000 - pos));
        double e = 0.0, diff = 0.0;
        for (size_t i = 0; i < whole.size(); ++i) { e += whole[i] * whole[i]; diff += std::fabs (whole[i] - split[i]); }
        CHECK (e > 1.0 && diff < 1e-3);
        // a hit on every beat, silence before the first one ends... and nothing between beats
        float mid = 0.0f;
        for (size_t i = 12000; i < 23000; ++i) mid = std::max (mid, std::fabs (whole[i]));
        CHECK (mid < 1e-4);
        CHECK (std::string (clickSoundName (sound)).size() > 2);
    }
    // accent off: the first beat is the same as the others
    ClickSettings on, off;
    off.accentOn = false;
    std::vector<float> a (48000, 0.0f), b (48000, 0.0f);
    ClickGenerator::render (t, on, sr, 0, a.data(), 48000);
    ClickGenerator::render (t, off, sr, 0, b.data(), 48000);
    double d1 = 0.0, dSame = 0.0;
    for (int i = 0; i < 1000; ++i) { d1 += std::fabs (a[(size_t) i] - b[(size_t) i]); dSame += std::fabs (b[(size_t) i] - b[(size_t) (24000 + i)]); }
    CHECK (d1 > 1.0 && dSame < 1e-3);
}

static void testPadNames()
{
    bool minor = false;
    CHECK (pbc::keyPitchClass ("C", minor) == 0 && ! minor);
    CHECK (pbc::keyPitchClass ("G#", minor) == 8 && ! minor);
    CHECK (pbc::keyPitchClass ("Ab", minor) == 8);
    CHECK (pbc::keyPitchClass ("Bb", minor) == 10);
    CHECK (pbc::keyPitchClass ("A#", minor) == 10);
    CHECK (pbc::keyPitchClass ("B", minor) == 11);
    CHECK (pbc::keyPitchClass ("F#m", minor) == 6 && minor);
    CHECK (pbc::keyPitchClass ("Am", minor) == 9 && minor);
    CHECK (pbc::keyPitchClass ("Dm", minor) == 2 && minor);
    CHECK (pbc::keyPitchClass ("Sib", minor) == 10 && ! minor);
    CHECK (pbc::keyPitchClass ("Re", minor) == 2);
    CHECK (pbc::keyPitchClass ("Sol", minor) == 7);
    CHECK (pbc::keyPitchClass ("Do", minor) == 0);
    CHECK (pbc::keyPitchClass ("Cb", minor) == 11);
    CHECK (pbc::keyPitchClass ("", minor) == -1);
    CHECK (pbc::keyPitchClass ("Ableton Folder Info", minor) == -1);
    CHECK (pbc::keyPitchClass ("Hello", minor) == -1);

    CHECK (pbc::padSoundNumber ("01_G# - G# Pad - Worship Pads Prayer.mp3") == 1);
    CHECK (pbc::padSoundNumber ("14_A - A Pad - Drone Pads.mp3") == 14);
    CHECK (pbc::padSoundNumber ("Pad D.wav") == 0);

    CHECK (pbc::padSoundLabel ("01_G# - G# Pad - Worship Pads Prayer.mp3") == "Worship Pads Prayer");
    CHECK (pbc::padSoundLabel ("02_A# - A# - Compressed Pads - Lukas Bueno Jr.mp3") == "Compressed Pads - Lukas Bueno Jr");
    CHECK (pbc::padSoundLabel ("03_A - A Pad - Ambient Pads 01.mp3") == "Ambient Pads 01");
    CHECK (pbc::padSoundLabel ("07_A# - Drone in a# - Worship Resource.mp3") == "Drone - Worship Resource");
    CHECK (pbc::padSoundLabel ("08_A# - Worship Pad Bb - Gm - Nuevos Adoradores.mp3") == "Worship - Nuevos Adoradores");
    CHECK (pbc::padSoundLabel ("09_C# - C#  Db Pad - Pianokely.mp3") == "Pianokely");
    CHECK (pbc::padSoundLabel ("10_A# - Bb Major  Ambient Pads - Lead Worship.mp3") == "Ambient Pads - Lead Worship");
    CHECK (pbc::padSoundLabel ("11_D - D - Lukas Bueno Jr.mp3") == "Lukas Bueno Jr");
    CHECK (pbc::padSoundLabel ("12_D - PAD D - Atmosphere Pads.mp3") == "Atmosphere Pads");
    CHECK (pbc::padSoundLabel ("14_D - D Pad - Drone Pads.mp3") == "Drone Pads");
    CHECK (pbc::padSoundLabel ("06_E - E - Dark Pads - Lukas Bueno Jr.mp3") == "Dark Pads - Lukas Bueno Jr");
}

static void testBaseClick()
{
    // the recorded "Base" click: on time at 48 and 44.1 kHz, accent louder than the beat, nothing between hits
    for (double sr : { 48000.0, 44100.0 })
    {
        TempoMap tm (128.0, { 4, 4 }, 0.0);
        ClickSettings s;
        CHECK (s.sound == ClickBase);
        std::vector<float> out ((size_t) (sr * 4.0), 0.0f);
        ClickGenerator::render (tm, s, sr, 0, out.data(), (int) out.size());
        const double beat = 60.0 / 128.0 * sr;
        for (int b = 0; b < 8; ++b)
        {
            const auto at = (size_t) std::llround (b * beat);
            float peak = 0.0f;
            size_t first = 0;
            for (size_t i = at; i < at + (size_t) (0.02 * sr) && i < out.size(); ++i)
            {
                if (first == 0 && std::abs (out[i]) > 0.05f) first = i;
                peak = std::max (peak, std::abs (out[i]));
            }
            CHECK (first >= at && first - at < (size_t) (0.001 * sr)); // starts within 1 ms of the beat
            CHECK (b % 4 == 0 ? peak > 0.8f : (peak > 0.4f && peak < 0.8f));
            float between = 0.0f;
            for (size_t i = at + (size_t) (0.03 * sr); i < at + (size_t) (beat * 0.9); ++i) between = std::max (between, std::abs (out[i]));
            CHECK (between < 1.0e-6f);
        }
    }
    CHECK (std::string (clickSoundName (ClickBase)) == "Base");
}

static void testClickMask()
{
    // a song click on bars 1-4 (4/4, 120 BPM), silence, then again on bar 7; the frames are 5 ms
    TempoMap tm (120.0, { 4, 4 }, 0.0);
    const double fs = 0.005;
    std::vector<float> peaks ((size_t) (16.0 / fs), 0.0f);
    auto hit = [&] (double t) { peaks[(size_t) (t / fs)] = 0.8f; };
    for (int b = 0; b < 16; ++b) hit (b * 0.5);          // bars 1-4
    for (int b = 24; b < 28; ++b) hit (b * 0.5 + 0.004); // bar 7, 4 ms late
    peaks[(size_t) (6.0 / fs)] = 0.8f;                   // a hole of 2 beats in bars 1-4 is filled...
    peaks[(size_t) (6.5 / fs)] = 0.0f;
    peaks[(size_t) (7.0 / fs)] = 0.0f;
    const auto m = detectClickBeats (peaks, fs, tm);
    for (int b = 0; b < 16; ++b) CHECK (m.covers (b));   // ...so all of bars 1-4 are covered
    for (int b = 16; b < 24; ++b) CHECK (! m.covers (b)); // bars 5-6: the app's click plays
    for (int b = 24; b < 28; ++b) CHECK (m.covers (b));
    CHECK (! m.covers (40));

    // rendering with the mask: nothing on covered beats, the click on the others
    ClickSettings s;
    s.mask = &m;
    std::vector<float> out (48000 * 16, 0.0f);
    ClickGenerator::render (tm, s, 48000.0, 0, out.data(), (int) out.size());
    auto peakAt = [&] (double t) { float p = 0; for (int i = 0; i < 1000; ++i) p = std::max (p, std::abs (out[(size_t) (t * 48000) + i])); return p; };
    CHECK (peakAt (1.0) < 1.0e-6f);
    CHECK (peakAt (8.5) > 0.3f);
    CHECK (peakAt (12.0) < 1.0e-6f);

    // a silent click track: no mask at all
    std::vector<float> silent (1000, 0.0f);
    CHECK (detectClickBeats (silent, fs, tm).on.empty());
}

static void testBarOne()
{
    // a song whose audio starts one bar before bar 1: a 1-bar "Count-in 1" there, then Count-in 2, Intro
    Song s;
    s.tempo = TempoMap (120.0, { 4, 4 }, 2.0);   // bar 1 at 2 s, bars of 2 s
    s.lengthSeconds = 40.0;
    auto add = [&] (int start, int len) { Section sc; sc.startBar = start; sc.lengthBars = len; s.sections.push_back (sc); };
    add (-1, 1); add (0, 2); add (2, 8);
    s.ensureSectionIds();
    Arrangement a; a.name = "A";
    for (const auto& sc : s.sections) a.blocks.push_back (sc.id);
    a.blocks.push_back (s.sections[1].id);
    s.arrangements.push_back (a);
    s.activeArrangement = 0;

    CHECK (s.removeBeforeBarOne() == 1);
    CHECK (s.sections.size() == 2 && s.sections[0].startBar == 0);
    CHECK (s.arrangements[0].blocks.size() == 3);      // the phantom block left the arrangement too
    s.fitSectionsToAudio();
    CHECK (s.sections[0].startBar == 0);               // and does not come back

    // bar 1 two bars later (at 6 s): the parts stay on the same audio
    s.setBarOneAt (6.0);
    CHECK (near (s.tempo.firstBarSeconds(), 6.0, 1e-9));
    CHECK (s.sections.size() == 1 && s.sections[0].startBar == 0); // Count-in 2 (bars -2..-1 now) is gone
}

static void testVoiceCommands()
{
    using namespace pbc;
    Song song;
    song.tempo = TempoMap (120.0);
    const int parts[] = { CountIn, Intro, Strofa, Ritornello, Strofa, Ritornello, Bridge, Ritornello, Finale };
    int bar = 0;
    for (int p : parts)
    {
        Section s;
        s.startBar = bar;
        s.lengthBars = 4;
        bar += 4;
        song.sections.push_back (s);
        setSectionPart (song, (int) song.sections.size() - 1, p);
    }
    renumberParts (song);
    const auto voc = voiceVocabulary (song);
    auto find = [&] (const char* phrase)
    {
        for (int i = 0; i < (int) voc.size(); ++i)
            for (const auto& p : voc[(size_t) i].phrases)
                if (p == phrase) return i;
        return -1;
    };
    // only the parts of this song
    CHECK (find ("vai al coro") >= 0);
    CHECK (find ("vai alla seconda strofa") >= 0);
    CHECK (find ("vai alla terza strofa") < 0);
    CHECK (find ("vai al pre coro") < 0);
    CHECK (find ("vai allo strumentale") < 0);
    CHECK (find ("ripeti la parte") >= 0);

    // where it goes: the next one that comes, or back if there is none after
    const auto blocks = buildPlayBlocks (song, 48000.0);
    CHECK (blocks.size() == 9);
    const auto& chorus = voc[(size_t) find ("vai al coro")];
    CHECK (resolveVoiceBlock (song, blocks, 2, chorus) == 3);
    CHECK (resolveVoiceBlock (song, blocks, 3, chorus) == 5);
    CHECK (resolveVoiceBlock (song, blocks, 7, chorus) == 7);
    CHECK (resolveVoiceBlock (song, blocks, 8, chorus) == 7);
    CHECK (resolveVoiceBlock (song, blocks, 8, voc[(size_t) find ("vai alla prima strofa")]) == 2);
    CHECK (resolveVoiceBlock (song, blocks, 0, voc[(size_t) find ("ripeti la parte")]) == -1);

    // text with small mistakes; sentences of a service never trigger anything
    CHECK (matchVoiceText (voc, "Vai al coro!") == find ("vai al coro"));
    CHECK (matchVoiceText (voc, "vai a il coro") == find ("vai al coro"));
    CHECK (matchVoiceText (voc, "Torna la strofa.") == find ("vai alla strofa"));
    CHECK (matchVoiceText (voc, "ripeti la parte") == find ("ripeti la parte"));
    for (const char* t : { "", "coro", "Grazie a tutti", "Alziamo le mani", "Signore ti lodiamo", "cantiamo insieme", "siete pronti", "vai" })
        CHECK (matchVoiceText (voc, t) == -1);

    // scores: clear winner / two close ones / better explained by something else
    CHECK (chooseVoiceCommand ({ -9.0, -2.0, -8.0 }, -1.0) == 1);
    CHECK (chooseVoiceCommand ({ -2.4, -2.0, -8.0 }, -1.0) == -1);
    CHECK (chooseVoiceCommand ({ -20.0, -14.0, -22.0 }, -3.0) == -1);
    CHECK (chooseVoiceCommand ({}, 0.0) == -1);
    // names with a date or a serial number don't overflow
    Section odd;
    odd.name = "Take 20261222123456789";
    CHECK (sectionNumber (odd) == 0);
    CHECK (parseCueFileName ("Chorus 99999999999.wav").number == 0);
}

static void testOutputs()
{
    Song s;
    for (int role : { 1, 2, 0, 0, 0, 0 }) { Track t; t.role = role; s.tracks.push_back (t); }
    auto outs = [&s] { std::vector<int> v; for (const auto& t : s.tracks) v.push_back (t.monoOutput); return v; };
    s.spreadOutputs (10);
    CHECK ((outs() == std::vector<int> { 0, 1, 2, 3, 4, 5 }));
    s.spreadOutputs (4); // the music shares, click and guide do not
    CHECK ((outs() == std::vector<int> { 0, 1, 2, 3, 2, 3 }));
    s.spreadOutputs (2);
    CHECK ((outs() == std::vector<int> { -1, -1, -1, -1, -1, -1 }));
    s.tracks[3].monoOutput = 7;
    s.manualOutputs = true;
    s.spreadOutputs (10);
    CHECK (s.tracks[3].monoOutput == 7 && s.tracks[0].monoOutput == -1);
}

static void testTags()
{
    auto build = [] (int version, bool unsync)
    {
        std::vector<uint8_t> frames;
        auto frame = [&] (const char* id, std::vector<uint8_t> body)
        {
            const auto n = body.size();
            for (int i = 0; i < (version == 2 ? 3 : 4); ++i) frames.push_back ((uint8_t) id[i]);
            if (version == 2) for (int s : { 16, 8, 0 }) frames.push_back ((uint8_t) (n >> s));
            else if (version == 3) for (int s : { 24, 16, 8, 0 }) frames.push_back ((uint8_t) (n >> s));
            else for (int s : { 21, 14, 7, 0 }) frames.push_back ((uint8_t) ((n >> s) & 127));
            if (version != 2) { frames.push_back (0); frames.push_back (0); }
            frames.insert (frames.end(), body.begin(), body.end());
        };
        frame (version == 2 ? "TP1" : "TPE1", { 0, 'J', 'o', 's', 0xe9 });                                   // Latin-1
        frame (version == 2 ? "TAL" : "TALB", { 1, 0xff, 0xfe, 'C', 0, 'i', 0, 't', 0, 0xe0, 0, 0, 0 });      // UTF-16
        std::vector<uint8_t> pic { 0, 'i', 'm', 'a', 'g', 'e', '/', 'j', 'p', 'g', 0, 3, 0, 0xff, 0xd8, 0xff, 0xe0 };
        for (int i = 0; i < 400; ++i) pic.push_back ((uint8_t) i);
        frame (version == 2 ? "PIC" : "APIC", pic);
        frame (version == 2 ? "TBP" : "TBPM", { 3, '7', '8' });
        if (unsync)
        {
            std::vector<uint8_t> u;
            for (auto b : frames) { u.push_back (b); if (b == 0xff) u.push_back (0); }
            frames = u;
        }
        std::vector<uint8_t> out { 'I', 'D', '3', (uint8_t) version, 0, (uint8_t) (unsync ? 0x80 : 0) };
        const auto n = frames.size() + 20;
        for (int s : { 21, 14, 7, 0 }) out.push_back ((uint8_t) ((n >> s) & 127));
        out.insert (out.end(), frames.begin(), frames.end());
        out.insert (out.end(), 20, 0);
        return out;
    };
    for (auto [v, u] : { std::pair<int, bool> { 2, false }, { 3, false }, { 4, false }, { 3, true } })
    {
        const auto d = build (v, u);
        const auto t = readId3 (d.data(), d.size());
        CHECK (t.artist == "Jos\xc3\xa9" && t.album == "Cit\xc3\xa0" && t.bpm == "78");
        CHECK (t.picture.size() == 404 && t.picture[1] == 0xd8);
        for (size_t cut = 0; cut < d.size(); ++cut) readId3 (d.data(), cut); // a broken file: nothing bad happens
    }
}

static void testVoiceIntent()
{
    using A = VoiceCommand::Action;
    struct Want { const char* said; A action; int part; int number; };
    for (const auto& w : std::vector<Want> {
             { "Ok regia, andiamo al coro", A::GoToPart, Ritornello, 0 }, { "Ok, adesso regia andiamo al coro.", A::GoToPart, Ritornello, 0 },
             { "regia, rifacciamo il coro", A::GoToPart, Ritornello, 0 }, { "Regia ancora il bridge!", A::GoToPart, Bridge, 0 },
             { "Reggia, vai alla seconda strofa", A::GoToPart, Strofa, 2 }, { "regia torniamo alla strofa due", A::GoToPart, Strofa, 2 },
             { "regia coro", A::GoToPart, Ritornello, 0 }, { "regia, andiamo al pre-coro", A::GoToPart, PreRitornello, 0 },
             { "Regia, dopo il coro andiamo al ponte", A::GoToPart, Bridge, 0 }, { "regia vai all'intro", A::GoToPart, Intro, 0 },
             { "Regia, facciamo lo strumentale", A::GoToPart, Instrumental, 0 }, { "regia ancora una volta", A::Repeat, -1, 0 },
             { "regia, ripetiamo", A::Repeat, -1, 0 }, { "Regia sfumiamo la musica", A::FadeOut, -1, 0 }, { "regia togli le basi", A::FadeOut, -1, 0 },
             { "regia, rimetti la musica", A::FadeIn, -1, 0 }, { "Regia, fermiamo tutto", A::Stop, -1, 0 }, { "regia prossima canzone", A::NextSong, -1, 0 },
             { "Ok regia, andiamo al coro. Ok regia, andiamo al coro. Ok regia, andiamo al", A::GoToPart, Ritornello, 0 }, { "regia, ripetela parte", A::Repeat, -1, 0 },
             { "regia andiamo alla fine", A::GoToPart, Finale, 0 },
             { "Ok regia, pronti per tornare sul coro", A::GoToPart, Ritornello, 0 }, { "regia, riandiamo sul coro", A::GoToPart, Ritornello, 0 },
             { "regia, pronti a rifare la seconda strofa", A::GoToPart, Strofa, 2 }, { "regia si torna sul bridge", A::GoToPart, Bridge, 0 } })
    {
        const auto i = parseVoiceIntent (w.said, "Regia");
        const bool ok = i.understood && i.command.action == w.action && (w.part < 0 || i.command.part == w.part) && i.command.number == w.number;
        if (! ok) std::printf ("intent: \"%s\" -> %s\n", w.said, describe (i).c_str());
        CHECK (ok);
        CHECK (i.risky == (w.action == A::Stop || w.action == A::NextSong));
    }
    for (const auto* s : { "andiamo al coro", "cantiamo insieme il coro", "la regia ci manda al coro", "grazie alla regia, andiamo al coro", "regia, non andiamo al coro",
                           "Regia, che bello quel coro stasera", "regia", "regia grazie", "regia strofa o coro", "Signore ti lodiamo ancora", "regia aspetta il coro", "" })
    {
        const auto i = parseVoiceIntent (s, "Regia");
        if (i.understood) std::printf ("intent: \"%s\" -> %s\n", s, describe (i).c_str());
        CHECK (! i.understood);
    }

    for (const auto* s : { "pronti per tornare sul coro", "rifacciamo il coro", "riandiamo sul coro" }) CHECK (parseWithoutName (s).understood && parseWithoutName (s).command.part == Ritornello);
    for (const auto* s : { "coro", "che bello questo coro di voci", "grazie Signore", "ripeti" }) CHECK (! parseWithoutName (s).understood);

    // sentences out of an open microphone: two of them over a room at -45 dB, then a band that starts
    const double sr = 16000.0;
    std::mt19937 rng (3);
    std::normal_distribution<float> n (0.0f, 1.0f);
    std::vector<float> x ((size_t) (30 * sr));
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / sr;
        const bool talk = (t > 4 && t < 6) || (t > 9 && t < 11.5) || (t > 26 && t < 28);
        const float band = t > 15 ? 0.03f : 0.0f;
        x[i] = (0.0056f + band) * n (rng) + (talk ? 0.25f * n (rng) * (0.6f + 0.4f * (float) std::sin (t * 25.0)) : 0.0f);
    }
    SpeechSegmenter s (sr);
    std::vector<double> ends, lengths;
    for (size_t i = 0; i < x.size(); i += 512)
        if (s.process (x.data() + i, (int) std::min<size_t> (512, x.size() - i)))
        {
            ends.push_back ((double) i / sr);
            lengths.push_back ((double) s.sentence().size() / sr);
        }
    auto near1 = [&] (double t, double len) { for (size_t i = 0; i < ends.size(); ++i) if (std::abs (ends[i] - t) < 0.4 && std::abs (lengths[i] - len) < 0.6) return true; return false; };
    CHECK (near1 (6.6, 3.0) && near1 (12.1, 3.5) && near1 (28.6, 3.0));
    CHECK (ends.size() <= 5); // the band's start may count as one or two
}

int main()
{
    testVoiceCommands();
    testPadNames();
    testBarOne();
    testClickMask();
    testBaseClick();
    testClickSounds();
    testEmptySongEditing();
    testHalveTempo();
    testSetMeter();
    testAccentEveryTwo();
    testRemoveTrack();
    testSeamlessPad();
    testCompoundClick();
    testTapGrid();
    testOutputs();
    testTags();
    testVoiceIntent();
    testLoops();
    testGuideCues();
    testArrangement();
    testGridDetect();
    testCues();
    testLoudness();
    testResampler();
    testParts();
    testClick();
    testPad();
    testTempoMap();
    testSong();
    testJump();
    testLtc();

    if (failures == 0) std::printf ("All tests passed.\n");
    else std::printf ("%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
