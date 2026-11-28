#include "Ltc.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
double ltcFramesPerSecond (LtcRate rate)
{
    switch (rate)
    {
        case LtcRate::Fps24:        return 24.0;
        case LtcRate::Fps25:        return 25.0;
        case LtcRate::Fps2997Drop:  return 30000.0 / 1001.0;
        case LtcRate::Fps30:        return 30.0;
    }
    return 25.0;
}

int ltcNominalFps (LtcRate rate)
{
    switch (rate)
    {
        case LtcRate::Fps24:        return 24;
        case LtcRate::Fps25:        return 25;
        case LtcRate::Fps2997Drop:  return 30;
        case LtcRate::Fps30:        return 30;
    }
    return 25;
}

Timecode framesToTimecode (int64_t n, LtcRate rate)
{
    Timecode tc;
    tc.dropFrame = (rate == LtcRate::Fps2997Drop);
    const int64_t fps = ltcNominalFps (rate);
    if (n < 0) n = 0;

    if (tc.dropFrame)
    {
        // 17982 real frames per 10 minutes; 2 frame numbers dropped each minute except every 10th.
        const int64_t d = n / 17982;
        const int64_t m = n % 17982;
        n += 18 * d + (m > 1 ? 2 * ((m - 2) / 1798) : 0);
    }

    tc.frames  = static_cast<int> (n % fps);
    tc.seconds = static_cast<int> ((n / fps) % 60);
    tc.minutes = static_cast<int> ((n / (fps * 60)) % 60);
    tc.hours   = static_cast<int> ((n / (fps * 3600)) % 24);
    return tc;
}

int64_t timecodeToFrames (const Timecode& tc, LtcRate rate)
{
    const int64_t fps = ltcNominalFps (rate);
    int64_t n = ((int64_t) tc.hours * 3600 + (int64_t) tc.minutes * 60 + tc.seconds) * fps + tc.frames;
    if (rate == LtcRate::Fps2997Drop)
    {
        const int64_t totalMinutes = (int64_t) tc.hours * 60 + tc.minutes;
        n -= 2 * (totalMinutes - totalMinutes / 10);
    }
    return n;
}

namespace
{
void putBits (std::array<uint8_t, 80>& b, int first, int count, int value)
{
    for (int i = 0; i < count; ++i)
        b[static_cast<size_t> (first + i)] = static_cast<uint8_t> ((value >> i) & 1);
}

int getBits (const std::array<uint8_t, 80>& b, int first, int count)
{
    int v = 0;
    for (int i = 0; i < count; ++i)
        v |= b[static_cast<size_t> (first + i)] << i;
    return v;
}
} // namespace

std::array<uint8_t, 80> buildLtcFrameBits (const Timecode& tc, LtcRate rate)
{
    std::array<uint8_t, 80> b {};
    putBits (b, 0, 4, tc.frames % 10);
    putBits (b, 8, 2, tc.frames / 10);
    b[10] = tc.dropFrame ? 1 : 0;
    putBits (b, 16, 4, tc.seconds % 10);
    putBits (b, 24, 3, tc.seconds / 10);
    putBits (b, 32, 4, tc.minutes % 10);
    putBits (b, 40, 3, tc.minutes / 10);
    putBits (b, 48, 4, tc.hours % 10);
    putBits (b, 56, 2, tc.hours / 10);

    // Sync word, bits 64..79: 0011 1111 1111 1101
    static const uint8_t sync[16] = { 0,0,1,1, 1,1,1,1, 1,1,1,1, 1,1,0,1 };
    for (int i = 0; i < 16; ++i) b[static_cast<size_t> (64 + i)] = sync[i];

    // Biphase polarity correction: make the number of '1' bits even so every frame
    // starts with the same polarity. 25 fps uses bit 59, the other rates bit 27.
    const size_t polarityBit = (rate == LtcRate::Fps25) ? 59 : 27;
    int ones = 0;
    for (auto v : b) ones += v;
    b[polarityBit] = (ones % 2) ? 1 : 0;
    return b;
}

Timecode parseLtcFrameBits (const std::array<uint8_t, 80>& b)
{
    Timecode tc;
    tc.frames  = getBits (b, 0, 4) + 10 * getBits (b, 8, 2);
    tc.dropFrame = b[10] != 0;
    tc.seconds = getBits (b, 16, 4) + 10 * getBits (b, 24, 3);
    tc.minutes = getBits (b, 32, 4) + 10 * getBits (b, 40, 3);
    tc.hours   = getBits (b, 48, 4) + 10 * getBits (b, 56, 2);
    return tc;
}

// ---------------------------------------------------------------------------

void LtcGenerator::prepare (double sampleRate, LtcRate rate)
{
    sampleRate_ = sampleRate;
    rate_ = rate;
    fps_ = ltcFramesPerSecond (rate);
    samplesPerFrame_ = sampleRate_ / fps_;
    bitDuration_ = samplesPerFrame_ / 80.0;
    started_ = false;
    pendingLocate_ = false;
    frame_ = 0;
    level_ = 1.0f;
    state_ = 0.0f;
}

void LtcGenerator::locateSeconds (double seconds)
{
    pendingFrame_ = std::max<int64_t> (0, static_cast<int64_t> (std::llround (seconds * fps_)));
    pendingLocate_ = true;
}

void LtcGenerator::startFrame (int64_t frameIndex, double carry)
{
    frame_ = frameIndex;
    bits_ = buildLtcFrameBits (framesToTimecode (frameIndex, rate_), rate_);
    posInFrame_ = carry;
    lastBit_ = -1;
    halfDone_ = false;
}

void LtcGenerator::render (float* out, int numSamples)
{
    if (pendingLocate_)
    {
        startFrame (pendingFrame_);
        pendingLocate_ = false;
        started_ = true;
    }
    else if (! started_)
    {
        startFrame (0);
        started_ = true;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        if (posInFrame_ >= samplesPerFrame_)
            startFrame (frame_ + 1, posInFrame_ - samplesPerFrame_);

        int bit = static_cast<int> (posInFrame_ / bitDuration_);
        if (bit > 79) bit = 79;

        if (bit != lastBit_)
        {
            level_ = -level_; // biphase mark: transition at the start of every bit
            lastBit_ = bit;
            halfDone_ = false;
        }
        if (! halfDone_ && bits_[static_cast<size_t> (bit)] != 0
            && (posInFrame_ - bit * bitDuration_) >= bitDuration_ * 0.5)
        {
            level_ = -level_; // extra mid-bit transition for a '1'
            halfDone_ = true;
        }

        const float target = level_ * amplitude_;
        if (smoothing_)
        {
            state_ += 0.7f * (target - state_);
            out[i] = state_;
        }
        else
        {
            out[i] = target;
        }
        posInFrame_ += 1.0;
    }
}
} // namespace pbc
