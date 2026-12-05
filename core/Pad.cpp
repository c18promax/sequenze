#include <cctype>
#include <cstring>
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

void PadMixer::prepare (double sampleRate, double fadeSeconds, double crossfadeSeconds)
{
    const int fadeSamples = std::max (1, static_cast<int> (sampleRate * fadeSeconds));
    step_ = 1.0f / static_cast<float> (fadeSamples);
    crossStep_ = 1.0f / static_cast<float> (std::max (1, static_cast<int> (sampleRate * crossfadeSeconds)));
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

    bool anyAudible = false;
    for (auto& v : voices_)
        if (v.buffer != nullptr && (v.target > 0.0f || v.level > 0.0f))
            anyAudible = true;
    const bool cross = cmd == Command::Play && buffer != nullptr && anyAudible;

    for (auto& v : voices_)
        if (v.buffer != nullptr)
        {
            v.target = 0.0f;
            if (cross && ! v.crossfade)
            {
                // from its S curve to the equal-power curve at the same loudness
                const float g = fadeGain (v.level, false);
                v.level = std::asin (std::min (1.0f, g)) / 1.5707963f;
            }
            v.crossfade = cross || v.crossfade;
            v.step = cross ? crossStep_ : step_;
        }

    if (cmd == Command::Play && buffer != nullptr)
    {
        Voice* slot = nullptr;
        for (auto& v : voices_)
            if (v.buffer == nullptr) { slot = &v; break; }
        if (slot == nullptr) // all busy (keys pressed quickly): take the quietest one
        {
            slot = &voices_[0];
            for (auto& v : voices_)
                if (fadeGain (v.level, v.crossfade) < fadeGain (slot->level, slot->crossfade))
                    slot = &v;
        }
        slot->buffer = std::move (buffer);
        slot->pos = 0;
        slot->level = 0.0f;
        slot->target = 1.0f;
        slot->crossfade = cross;
        slot->step = cross ? crossStep_ : step_;
    }
}

float PadMixer::fadeGain (float level, bool crossfade)
{
    const float l = std::min (1.0f, std::max (0.0f, level));
    if (crossfade)
        return std::sin (l * 1.5707963f);                 // equal power: two different pads keep the loudness
    return 0.5f - 0.5f * std::cos (l * 3.14159265f);      // soft start and soft end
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

        // the level moves linearly; the gain follows the curve, interpolated in short pieces
        const float step = v.step > 0.0f ? v.step : step_;
        for (int done = 0; done < numSamples;)
        {
            const int n = std::min (32, numSamples - done);
            const float startLevel = v.level;
            float endLevel = startLevel;
            int moving = n; // samples until the target is reached in this piece
            if (startLevel != v.target)
            {
                const float need = std::abs (v.target - startLevel) / step;
                if (need < (float) n) moving = std::max (1, (int) std::ceil (need));
                endLevel = startLevel < v.target ? std::min (v.target, startLevel + step * (float) moving)
                                                 : std::max (v.target, startLevel - step * (float) moving);
            }
            const float g0 = gain * fadeGain (startLevel, v.crossfade);
            const float g1 = gain * fadeGain (endLevel, v.crossfade);
            const float dg = (g1 - g0) / (float) moving;
            float g = g0;
            for (int i = 0; i < n; ++i)
            {
                g = i < moving ? g + dg : g1;
                left[done + i] += g * bl[v.pos];
                right[done + i] += g * br[v.pos];
                if (++v.pos >= length)
                    v.pos = 0;
            }
            v.level = endLevel;
            done += n;
        }
        if (v.level >= 1.0f && v.target >= 1.0f)
            v.crossfade = false; // in place: the next fade-out (stop) uses the soft curve
        if (v.target <= 0.0f && v.level <= 0.0f)
            v.buffer.reset(); // fade-out finished (the last reference lives in keepAlive_)
        else
            anyActive = true;
    }

    active_.store (anyActive);
}
} // namespace pbc

namespace pbc
{
// ---------------------------------------------------------------------------------------
// Pads by key: names
// ---------------------------------------------------------------------------------------

namespace
{
std::string lowerAscii (std::string s)
{
    for (auto& ch : s) ch = (char) std::tolower ((unsigned char) ch);
    return s;
}

std::string trimmed (const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace ((unsigned char) s[a])) ++a;
    while (b > a && std::isspace ((unsigned char) s[b - 1])) --b;
    return s.substr (a, b - a);
}

// A single word that only names a key or a pad ("A#", "Bb", "F#m", "Pad", "Major"...).
bool isKeyWord (const std::string& w)
{
    const auto l = lowerAscii (w);
    if (l == "pad" || l == "major" || l == "minor" || l == "in" || l == "maj" || l == "min")
        return true;
    bool minor = false;
    return w.size() <= 4 && keyPitchClass (w, minor) >= 0 && ! (w.size() > 1 && std::isdigit ((unsigned char) w[1]));
}
} // namespace

int keyPitchClass (const std::string& keyIn, bool& minor)
{
    minor = false;
    std::string k;
    for (char ch : keyIn) if (! std::isspace ((unsigned char) ch)) k += ch;
    if (k.empty())
        return -1;
    const auto l = lowerAscii (k);

    int pc = -1;
    size_t i = 0;
    // Italian names first (longest match): do re mi fa sol la si
    static const std::pair<const char*, int> italian[] = { { "sol", 7 }, { "do", 0 }, { "re", 2 }, { "mi", 4 },
                                                           { "fa", 5 }, { "la", 9 }, { "si", 11 } };
    for (auto [name, value] : italian)
    {
        const size_t n = std::strlen (name);
        if (l.compare (0, n, name) == 0)
        {
            pc = value;
            i = n;
            break;
        }
    }
    if (pc < 0)
    {
        static const int base[] = { 9, 11, 0, 2, 4, 5, 7 }; // a b c d e f g
        if (l[0] < 'a' || l[0] > 'g')
            return -1;
        pc = base[l[0] - 'a'];
        i = 1;
    }

    if (i < l.size() && (l[i] == '#' || k[i] == 'b'))
    {
        pc += l[i] == '#' ? 1 : -1;
        ++i;
    }
    const auto rest = l.substr (i);
    if (rest == "m" || rest == "min" || rest == "minor" || rest == "-" || rest == "minore")
        minor = true;
    else if (! (rest.empty() || rest == "maj" || rest == "major" || rest == "maggiore"))
        return -1;
    return (pc % 12 + 12) % 12;
}

int padSoundNumber (const std::string& fileName)
{
    int n = 0;
    size_t i = 0;
    while (i < fileName.size() && i < 4 && std::isdigit ((unsigned char) fileName[i]))
        n = n * 10 + (fileName[i++] - '0');
    if (i == 0 || i >= fileName.size())
        return 0;
    const char sep = fileName[i];
    return (sep == '_' || sep == ' ' || sep == '-' || sep == '.') ? n : 0;
}

std::string padSoundLabel (const std::string& fileName)
{
    std::string name = fileName;
    const auto dot = name.find_last_of ('.');
    if (dot != std::string::npos && dot + 5 >= name.size())
        name = name.substr (0, dot);

    // "01_D - D Pad - Worship Pads Prayer": drop the number and the key folder name
    size_t start = 0;
    while (start < name.size() && std::isdigit ((unsigned char) name[start])) ++start;
    if (start > 0 && start < name.size() && name[start] == '_')
    {
        const auto dash = name.find (" - ", start);
        start = dash == std::string::npos ? start + 1 : dash + 3;
    }
    else
        start = 0;

    // split on " - ", drop the key words in each part, drop empty parts
    std::vector<std::string> parts;
    size_t pos = start;
    while (pos <= name.size())
    {
        auto next = name.find (" - ", pos);
        if (next == std::string::npos) next = name.size();
        std::string part, word;
        std::string seg = name.substr (pos, next - pos) + " ";
        for (char ch : seg)
        {
            if (std::isspace ((unsigned char) ch))
            {
                if (! word.empty() && ! isKeyWord (word))
                    part += (part.empty() ? "" : " ") + word;
                word.clear();
            }
            else
                word += ch;
        }
        if (! part.empty())
            parts.push_back (part);
        pos = next + 3;
    }

    std::string out;
    for (const auto& p : parts)
        out += (out.empty() ? "" : " - ") + p;
    return out.empty() ? trimmed (name) : out;
}
} // namespace pbc
