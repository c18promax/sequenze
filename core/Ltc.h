#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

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

// "HH:MM:SS:FF". Typed by hand also with ; . or spaces, or as eight digits; false if it is not a time of the day
bool parseTimecode (const std::string& text, Timecode& tc);
std::string timecodeText (const Timecode& tc);
// The same start at this rate: frames the rate does not have (29 at 25 fps, the dropped 00 and 01) become the nearest it has
int64_t startFrames (const Timecode& start, LtcRate rate);

// A start for one more song: whole hours from 01:00:00:00, then every half hour, 15, 10, 5 minutes... where no other
// song is going on. `used`: start (seconds) and length of the others.
struct LtcSpan { double start = 0.0, length = 0.0; };
std::string nextLtcStart (const std::vector<LtcSpan>& used);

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

    // Jump to a position: the next sample is exactly there, even in the middle of a frame.
    void locateSeconds (double seconds) { locate (seconds * fps_); }
    void locate (double frames);
    double fps() const { return fps_; }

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
    double pendingFrame_ = 0.0;
};
} // namespace pbc
