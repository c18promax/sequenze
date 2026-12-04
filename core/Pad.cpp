#include "Pad.h"
#include <cmath>
#include <algorithm>

namespace pbc
{
bool makeSeamlessLoop (std::vector<float>& left, std::vector<float>& right, double sampleRate, double maxSeconds)
{
    const size_t n = std::min (left.size(), right.size());
    const size_t win = (size_t) std::max (1.0, sampleRate * 0.5); // half-second loudness windows
    if (n < win * 4)
        return false;

    // loudness of each window, and the steady level (the median)
    const size_t numWin = n / win;
    std::vector<double> rms (numWin);
    for (size_t w = 0; w < numWin; ++w)
    {
        double acc = 0.0;
        for (size_t i = w * win; i < (w + 1) * win; ++i)
            acc += 0.5 * ((double) left[i] * left[i] + (double) right[i] * right[i]);
        rms[w] = std::sqrt (acc / (double) win);
    }
    std::vector<double> sorted (rms);
    std::nth_element (sorted.begin(), sorted.begin() + (long) (numWin / 2), sorted.end());
    const double steady = sorted[numWin / 2];
    if (steady <= 1e-6)
        return false;

    // the steady part: from the first to the last window within 6 dB of the median level
    size_t a = 0, b = numWin;
    while (a < numWin && rms[a] < steady * 0.5) ++a;
    while (b > a && rms[b - 1] < steady * 0.5) --b;
    size_t start = a * win, end = b * win;
    if (end <= start + win * 4) { start = 0; end = n; } // no clear steady part: use it all
    const size_t maxLen = (size_t) (maxSeconds * sampleRate);
    if (end - start > maxLen) end = start + maxLen;
    const size_t len = end - start;

    // end blended into the start: out[i] = start[i] * fade-in + tail[i] * fade-out (equal power)
    const size_t xf = std::min ((size_t) (8.0 * sampleRate), len / 4);
    const size_t outLen = len - xf;
    std::vector<float> outL (outLen), outR (outLen);
    for (size_t i = 0; i < outLen; ++i)
    {
        float l = left[start + i], r = right[start + i];
        if (i < xf)
        {
            const double t = ((double) i + 0.5) / (double) xf;
            const float gIn = (float) std::sin (t * 1.5707963267948966), gOut = (float) std::cos (t * 1.5707963267948966);
            l = l * gIn + left[start + outLen + i] * gOut;
            r = r * gIn + right[start + outLen + i] * gOut;
        }
        outL[i] = l;
        outR[i] = r;
    }
    left = std::move (outL);
    right = std::move (outR);
    return true;
}

void PadMixer::prepare (double sampleRate, double fadeSeconds)
{
    const int fadeSamples = std::max (1, static_cast<int> (sampleRate * fadeSeconds));
    step_ = 1.0f / static_cast<float> (fadeSamples);
    for (auto& v : voices_)
        v = Voice();
    active_ = false;
}

void PadMixer::play (std::shared_ptr<const PadBuffer> buffer)
{
    if (buffer == nullptr || buffer->left.empty() || buffer->left.size() != buffer->right.size())
        return;

    keepAlive_.push_back (buffer); // so the audio thread never releases the last reference
    std::lock_guard<std::mutex> lock (mutex_);
    pendingCommand_ = Command::Play;
    pendingBuffer_ = std::move (buffer);
}

void PadMixer::stop()
{
    std::lock_guard<std::mutex> lock (mutex_);
    pendingCommand_ = Command::Stop;
    pendingBuffer_.reset();
}

void PadMixer::collectGarbage()
{
    keepAlive_.erase (std::remove_if (keepAlive_.begin(), keepAlive_.end(),
                                      [] (const std::shared_ptr<const PadBuffer>& p) { return p.use_count() <= 1; }),
                      keepAlive_.end());
}

void PadMixer::applyPending()
{
    Command cmd = Command::None;
    std::shared_ptr<const PadBuffer> buffer;

    if (mutex_.try_lock()) // never wait on the audio thread: try again next block
    {
        cmd = pendingCommand_;
        buffer = std::move (pendingBuffer_);
        pendingCommand_ = Command::None;
        mutex_.unlock();
    }

    if (cmd == Command::None)
        return;

    for (auto& v : voices_)
        if (v.buffer != nullptr)
            v.target = 0.0f;

    if (cmd == Command::Play && buffer != nullptr)
    {
        for (auto& v : voices_)
        {
            if (v.buffer == nullptr)
            {
                v.buffer = std::move (buffer);
                v.pos = 0;
                v.level = 0.0f;
                v.target = 1.0f;
                break;
            }
        }
    }
}

void PadMixer::process (float* left, float* right, int numSamples)
{
    applyPending();

    const float gain = gain_.load();
    bool anyActive = false;

    for (auto& v : voices_)
    {
        if (v.buffer == nullptr)
            continue;

        const float* bl = v.buffer->left.data();
        const float* br = v.buffer->right.data();
        const size_t length = v.buffer->left.size();

        for (int i = 0; i < numSamples; ++i)
        {
            if (v.level < v.target)      v.level = std::min (v.target, v.level + step_);
            else if (v.level > v.target) v.level = std::max (v.target, v.level - step_);

            left[i] += gain * v.level * bl[v.pos];
            right[i] += gain * v.level * br[v.pos];
            if (++v.pos >= length)
                v.pos = 0;
        }

        if (v.target <= 0.0f && v.level <= 0.0f)
            v.buffer.reset(); // fade-out finished (the last reference lives in keepAlive_)
        else
            anyActive = true;
    }

    active_.store (anyActive);
}
} // namespace pbc
