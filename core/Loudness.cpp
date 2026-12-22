#include "Loudness.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace pbc
{
namespace
{
constexpr double pi = 3.14159265358979323846;
}

LoudnessMeter::LoudnessMeter (double sampleRate, int numChannels)
    : sr (sampleRate), numCh (std::max (1, numChannels))
{
    // K-weighting for any sample rate (same analog prototype as the BS.1770 48 kHz coefficients)
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (pi * f0 / sr);
        const double Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        shelf = { (Vh + Vb * K / Q + K * K) / a0, 2.0 * (K * K - Vh) / a0, (Vh - Vb * K / Q + K * K) / a0,
                  2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (pi * f0 / sr);
        const double a0 = 1.0 + K / Q + K * K;
        highpass = { 1.0, -2.0, 1.0, 2.0 * (K * K - 1.0) / a0, (1.0 - K / Q + K * K) / a0 };
    }
    subBlockLen = std::max (1, (int) std::lround (sr * 0.1));

    // true peak: 4 phases of a 48-tap Kaiser-windowed sinc interpolator
    tpTable.assign (48, 0.0f);
    for (int p = 0; p < 4; ++p)
        for (int j = 0; j < 12; ++j)
        {
            const double d = (double) j - 6.0 + p / 4.0;
            const double x = d / 6.5;
            const double w = std::abs (x) < 1.0 ? (0.42 + 0.5 * std::cos (pi * x) + 0.08 * std::cos (2 * pi * x)) : 0.0;
            const double s = std::abs (d) < 1e-12 ? 1.0 : std::sin (pi * d) / (pi * d);
            tpTable[(size_t) (p * 12 + j)] = (float) (s * w);
        }
    for (int p = 0; p < 4; ++p)
    {
        float sum = 0.0f;
        for (int j = 0; j < 12; ++j) sum += std::abs (tpTable[(size_t) (p * 12 + j)]);
        tpMaxGain = std::max (tpMaxGain, sum * 1.0001f);
    }
    state.resize ((size_t) numCh);
    for (auto& c : state)
        c.line.assign (11 + chunk, 0.0f);
}

void LoudnessMeter::process (const float* const* channels, int numSamples)
{
    double energy[chunk];
    for (int start = 0; start < numSamples; start += chunk)
    {
        const int n = std::min ((int) chunk, numSamples - start);
        std::fill (energy, energy + n, 0.0);
        for (int c = 0; c < numCh; ++c)
        {
            auto& st = state[(size_t) c];
            const float* in = channels[c] + start;

            // K-weighting: direct form II transposed, two stages
            double z1a = st.z1a, z2a = st.z2a, z1b = st.z1b, z2b = st.z2b;
            for (int i = 0; i < n; ++i)
            {
                const double x = in[i];
                const double y1 = shelf.b0 * x + z1a;
                z1a = shelf.b1 * x - shelf.a1 * y1 + z2a;
                z2a = shelf.b2 * x - shelf.a2 * y1;
                const double y2 = highpass.b0 * y1 + z1b;
                z1b = highpass.b1 * y1 - highpass.a1 * y2 + z2b;
                z2b = highpass.b2 * y1 - highpass.a2 * y2;
                energy[i] += y2 * y2; // channel weights are 1 for L, R (and mono)
            }
            st.z1a = z1a; st.z2a = z2a; st.z1b = z1b; st.z2b = z2b;

            // true peak: the interpolator runs only where it could find a new maximum
            float* line = st.line.data();
            std::copy (in, in + n, line + 11);
            float around = 0.0f, here = 0.0f;
            for (int i = 0; i < 11; ++i) around = std::max (around, std::abs (line[i]));
            for (int i = 0; i < n; ++i) here = std::max (here, std::abs (in[i]));
            if (std::max (around, here) * tpMaxGain > peak)
                for (int i = 0; i < n; ++i)
                    for (int p = 0; p < 4; ++p)
                    {
                        const float* t = tpTable.data() + p * 12;
                        const float* x = line + 11 + i;
                        float acc = 0.0f;
                        for (int j = 0; j < 12; ++j)
                            acc += x[-j] * t[j];
                        peak = std::max (peak, std::abs (acc));
                    }
            peak = std::max (peak, here);
            std::copy (line + n, line + n + 11, line);
        }

        for (int i = 0; i < n; ++i)
        {
            subEnergy += energy[i];
            if (++subCount == subBlockLen)
            {
                subBlocks.push_back (subEnergy / subBlockLen);
                subEnergy = 0.0;
                subCount = 0;
            }
        }
    }
}

double LoudnessMeter::integratedLufs() const
{
    if (subBlocks.size() < 4)
        return -100.0;

    std::vector<double> blocks; // 400 ms, 75% overlap
    blocks.reserve (subBlocks.size());
    for (size_t i = 3; i < subBlocks.size(); ++i)
        blocks.push_back ((subBlocks[i] + subBlocks[i - 1] + subBlocks[i - 2] + subBlocks[i - 3]) * 0.25);

    auto lufs = [] (double ms) { return -0.691 + 10.0 * std::log10 (ms + 1e-30); };

    double sum = 0.0;
    int n = 0;
    for (double b : blocks)
        if (lufs (b) > -70.0) { sum += b; ++n; }
    if (n == 0)
        return -100.0;

    const double relGate = lufs (sum / n) - 10.0;
    sum = 0.0;
    n = 0;
    for (double b : blocks)
        if (lufs (b) > -70.0 && lufs (b) > relGate) { sum += b; ++n; }
    return n == 0 ? -100.0 : lufs (sum / n);
}

double LoudnessMeter::truePeakDb() const
{
    return 20.0 * std::log10 ((double) peak + 1e-12);
}

float levellerGainDb (double measuredLufs, double truePeakDb, double targetLufs, double ceilingDbtp)
{
    if (measuredLufs < -60.0)
        return 0.0f;
    double g = targetLufs - measuredLufs;
    g = std::min (g, ceilingDbtp - truePeakDb);
    return (float) std::clamp (g, -24.0, 24.0);
}

// ---- roles ---------------------------------------------------------------------------------------
namespace
{
std::string lower (std::string s)
{
    for (auto& c : s) c = (char) std::tolower ((unsigned char) c);
    return s;
}

std::vector<std::string> tokens (const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char ch : lower (s))
    {
        if (std::isalnum ((unsigned char) ch) || ch == '#')
            cur += ch;
        else if (! cur.empty()) { out.push_back (cur); cur.clear(); }
    }
    if (! cur.empty()) out.push_back (cur);
    return out;
}

bool hasToken (const std::vector<std::string>& t, std::initializer_list<const char*> words, bool prefix = false)
{
    for (const auto& x : t)
        for (const char* w : words)
            if (prefix ? x.rfind (w, 0) == 0 : x == w)
                return true;
    return false;
}

bool isKeyToken (const std::string& t)
{
    if (t.empty() || t[0] < 'a' || t[0] > 'g')
        return false;
    std::string rest = t.substr (1);
    for (const char* acc : { "#", "b", "sharp", "flat", "s" })
        if (rest.rfind (acc, 0) == 0) { rest = rest.substr (std::string (acc).size()); break; }
    return rest.empty() || rest == "m" || rest == "min" || rest == "minor" || rest == "maj" || rest == "major";
}
} // namespace

TrackRole guessTrackRole (const std::string& stemName)
{
    const auto t = tokens (stemName);
    if (hasToken (t, { "click", "clic", "clik", "clk", "metronome", "metronomo", "metro" }))
        return TrackRole::Click;
    if (hasToken (t, { "guide", "guida", "guides", "cue", "cues", "vg", "count", "countin", "talkback" }))
        return TrackRole::Guide;
    if (hasToken (t, { "drum", "drums", "batteria", "kick", "cassa", "snare", "rullante", "hat", "hihat", "hh", "toms",
                       "tom", "overhead", "overheads", "oh", "perc", "percussion", "percussioni", "percs", "cymbals",
                       "piatti", "shaker", "tamb", "tambourine", "claps", "clap" }))
        return TrackRole::Drums;
    if (hasToken (t, { "vox", "vocal", "vocals", "voce", "voci", "bgv", "bgvs", "choir", "coro", "cori", "backing",
                       "bv", "bvs", "lead", "harmony" }))
        return TrackRole::Vocals;
    return TrackRole::Music;
}

const char* trackRoleName (TrackRole r)
{
    switch (r)
    {
        case TrackRole::Click: return "Click";
        case TrackRole::Guide: return "Guida";
        case TrackRole::Drums: return "Batteria";
        case TrackRole::Vocals: return "Voci";
        default: return "Musica";
    }
}

bool roleIsLevelled (TrackRole r) { return r == TrackRole::Click || r == TrackRole::Guide; }
bool roleIsTransposed (TrackRole r) { return r == TrackRole::Music || r == TrackRole::Vocals; }

// ---- keys ----------------------------------------------------------------------------------------
std::string transposeKeyName (const std::string& key, int semitones)
{
    static const char* majors[] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    static const char* minors[] = { "Cm", "C#m", "Dm", "Ebm", "Em", "Fm", "F#m", "Gm", "G#m", "Am", "Bbm", "Bm" };
    static const int base[] = { 9, 11, 0, 2, 4, 5, 7 }; // a b c d e f g

    std::string k;
    for (char c : key) if (! std::isspace ((unsigned char) c)) k += c;
    auto fallback = [&] { return key + (semitones >= 0 ? " +" : " ") + std::to_string (semitones); };
    if (k.empty())
        return fallback();

    const char letter = (char) std::tolower ((unsigned char) k[0]);
    if (letter < 'a' || letter > 'g')
        return fallback();
    int pc = base[letter - 'a'];
    size_t i = 1;
    if (i < k.size() && (k[i] == '#' || k[i] == 'b')) { pc += k[i] == '#' ? 1 : -1; ++i; }
    const std::string rest = lower (k.substr (i));
    bool minor = false;
    if (rest == "m" || rest == "min" || rest == "minor" || rest == "-") minor = true;
    else if (! (rest.empty() || rest == "maj" || rest == "major")) return fallback();

    pc = ((pc + semitones) % 12 + 12) % 12;
    return minor ? minors[pc] : majors[pc];
}

std::string normalisedStemName (const std::string& name)
{
    std::string base = name;
    const auto dot = base.find_last_of ('.');
    if (dot != std::string::npos && base.size() - dot <= 5)
        base = base.substr (0, dot);

    std::string out;
    const auto tk = tokens (base);
    for (size_t idx = 0; idx < tk.size(); ++idx)
    {
        const auto& t = tk[idx];
        if (isKeyToken (t) || t == "key" || t == "in" || t == "tonalita" || t == "tono" || t == "tone")
            continue;
        if (idx == 0 && tk.size() > 1 && std::all_of (t.begin(), t.end(), [] (char c) { return std::isdigit ((unsigned char) c); }))
            continue; // "03 Bass": track-number prefix
        if (! out.empty()) out += ' ';
        out += t;
    }
    return out;
}

std::vector<int> matchFilesToTracks (const std::vector<std::string>& trackNames,
                                     const std::vector<std::string>& fileNames)
{
    std::vector<int> result (trackNames.size(), -1);
    std::vector<bool> used (fileNames.size(), false);
    std::vector<std::string> nf;
    for (const auto& f : fileNames) nf.push_back (normalisedStemName (f));

    for (size_t t = 0; t < trackNames.size(); ++t) // exact names first
    {
        const auto n = normalisedStemName (trackNames[t]);
        for (size_t f = 0; f < nf.size(); ++f)
            if (! used[f] && ! n.empty() && nf[f] == n) { result[t] = (int) f; used[f] = true; break; }
    }
    for (size_t t = 0; t < trackNames.size(); ++t) // then a unique "contains" match
    {
        if (result[t] >= 0) continue;
        const auto n = normalisedStemName (trackNames[t]);
        if (n.empty()) continue;
        int found = -1, count = 0;
        for (size_t f = 0; f < nf.size(); ++f)
            if (! used[f] && ! nf[f].empty() && (nf[f].find (n) != std::string::npos || n.find (nf[f]) != std::string::npos))
            { found = (int) f; ++count; }
        if (count == 1) { result[t] = found; used[(size_t) found] = true; }
    }
    return result;
}
} // namespace pbc
