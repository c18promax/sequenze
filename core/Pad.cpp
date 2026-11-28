#include "Pad.h"
#include <algorithm>

namespace pbc
{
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
