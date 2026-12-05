#pragma once
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace pbc
{
// Pads by key: a folder with one sub-folder per key ("C", "C#", "Db"...), the same numbered sounds in
// each ("01_D - D Pad - Worship Pads Prayer.mp3"). These helpers read those names.

// Pitch class 0-11 (C = 0) of a key name: "D", "Bb", "F#m", "Am", "Sib", "Re" ... -1 if not a key.
// minor tells whether it is a minor key.
int keyPitchClass (const std::string& key, bool& minor);
// The sound number at the start of a file name ("01_D - ..." -> 1), 0 if none.
int padSoundNumber (const std::string& fileName);
// A short label for the sound without the key: "01_D - D Pad - Worship Pads Prayer.mp3" -> "Worship Pads Prayer".
std::string padSoundLabel (const std::string& fileName);

// A pad is a short seamless loop (already cross-faded), kept in RAM as stereo float.
struct PadBuffer
{
    std::vector<float> left, right; // same length, > 0
};

// Turns a pad recording into a seamless endless loop: keeps the steady part (no swell at the start,
// no fade at the end, at most maxSeconds), then blends its end into its start with a long equal-power
// cross-fade, so the wrap is inaudible. left / right are replaced; returns false if too short.
bool makeSeamlessLoop (std::vector<float>& left, std::vector<float>& right, double sampleRate, double maxSeconds = 90.0);

// Plays pad loops with fade in / out and cross-fades when the pad changes.
// play() / stop() / collectGarbage() are for the message thread, process() for the audio thread.
// The audio thread never blocks and never frees memory.
class PadMixer
{
public:
    // fadeSeconds: pad on / off; crossfadeSeconds: from one pad to another (equal power: no dip)
    void prepare (double sampleRate, double fadeSeconds = 2.0, double crossfadeSeconds = 6.0);
    void setGain (float linearGain) { gain_.store (linearGain); }

    void play (std::shared_ptr<const PadBuffer> buffer);
    void stop();
    void collectGarbage();

    // Adds the pad to left / right.
    void process (float* left, float* right, int numSamples);

    bool isActive() const { return active_.load(); }

private:
    struct Voice
    {
        std::shared_ptr<const PadBuffer> buffer;
        size_t pos = 0;
        float level = 0.0f;   // 0..1 along the fade
        float target = 0.0f;
        float step = 0.0f;    // per sample
        bool crossfade = false; // equal-power curve (two pads at once) or a soft S curve (alone)
    };
    static float fadeGain (float level, bool crossfade);

    enum class Command { None, Play, Stop };

    void applyPending();

    static constexpr int numVoices = 3;
    Voice voices_[numVoices];

    std::mutex mutex_;                     // guards the pending command only
    Command pendingCommand_ = Command::None;
    std::shared_ptr<const PadBuffer> pendingBuffer_;
    std::vector<std::shared_ptr<const PadBuffer>> keepAlive_; // message thread: last owner of every buffer

    float step_ = 1.0f / 96000.0f;
    float crossStep_ = 1.0f / 288000.0f;
    std::atomic<float> gain_ { 0.8f };
    std::atomic<bool> active_ { false };
};
} // namespace pbc
