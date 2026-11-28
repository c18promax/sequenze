#pragma once
#include <array>
#include <cstdint>

namespace pbc
{
enum class LtcRate { Fps24, Fps25, Fps2997Drop, Fps30 };

struct Timecode
{
    int hours = 0, minutes = 0, seconds = 0, frames = 0;
    bool dropFrame = false;

    bool operator== (const Timecode& o) const
    {
        return hours == o.hours && minutes == o.minutes && seconds == o.seconds
            && frames == o.frames && dropFrame == o.dropFrame;
    }
};

double ltcFramesPerSecond (LtcRate rate); // exact (29.97 -> 30000/1001)
int ltcNominalFps (LtcRate rate);         // counting base (29.97 DF -> 30)

Timecode framesToTimecode (int64_t frameCount, LtcRate rate); // wraps at 24 h
int64_t timecodeToFrames (const Timecode& tc, LtcRate rate);

// 80-bit SMPTE 12M frame (bit 0 is transmitted first).
std::array<uint8_t, 80> buildLtcFrameBits (const Timecode& tc, LtcRate rate);
Timecode parseLtcFrameBits (const std::array<uint8_t, 80>& bits);

// Biphase-mark LTC audio generator. Not thread-safe: call prepare/locate/render
// from the same (audio) thread while running.
class LtcGenerator
{
public:
    void prepare (double sampleRate, LtcRate rate);
    void setAmplitude (float a) { amplitude_ = a; }
    void setEdgeSmoothing (bool on) { smoothing_ = on; }

    // Jump to a timeline position (seconds, including the song's hour offset).
    // The current frame is abandoned and a new one starts at the next sample.
    // Rounds to the nearest frame (max error: half a frame).
    void locateSeconds (double seconds);

    void render (float* out, int numSamples);

    LtcRate rate() const { return rate_; }

private:
    void startFrame (int64_t frameIndex, double carry = 0.0);

    double sampleRate_ = 48000.0;
    LtcRate rate_ = LtcRate::Fps25;
    double fps_ = 25.0;
    double samplesPerFrame_ = 1920.0;
    double bitDuration_ = 24.0;

    std::array<uint8_t, 80> bits_ {};
    int64_t frame_ = 0;
    double posInFrame_ = 0.0;
    int lastBit_ = -1;
    bool halfDone_ = false;
    float level_ = 1.0f;
    float state_ = 0.0f;
    float amplitude_ = 0.5f;
    bool smoothing_ = true;
    bool started_ = false;
    bool pendingLocate_ = false;
    int64_t pendingFrame_ = 0;
};
} // namespace pbc
