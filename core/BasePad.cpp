#define _USE_MATH_DEFINES
#include "BasePad.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <random>

namespace pbc
{
namespace
{
using Bin = std::complex<float>;

// inverse transform in place, n a power of two (not scaled: the level is set at the end)
void inverseFft (std::vector<Bin>& x)
{
    const size_t n = x.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (x[i], x[j]);
    }
    std::vector<Bin> turn (n / 2);
    for (size_t k = 0; k < n / 2; ++k)
        turn[k] = Bin ((float) std::cos (2.0 * M_PI * (double) k / (double) n), (float) std::sin (2.0 * M_PI * (double) k / (double) n));
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const size_t half = len / 2, step = n / len;
        for (size_t i = 0; i < n; i += len)
            for (size_t k = 0; k < half; ++k)
            {
                const Bin a = x[i + k], w = turn[k * step], c = x[i + k + half];
                const Bin b (c.real() * w.real() - c.imag() * w.imag(), c.real() * w.imag() + c.imag() * w.real());
                x[i + k] = a + b;
                x[i + k + half] = a - b;
            }
    }
}
} // namespace

bool renderBasePad (int pitchClass, double sampleRate, std::vector<float>& left, std::vector<float>& right)
{
    if (pitchClass < 0 || pitchClass > 11 || sampleRate < 8000.0) return false;
    size_t n = 1;
    while ((double) n < 30.0 * sampleRate) n <<= 1;
    const double perBin = sampleRate / (double) n;

    // the lowest note between F#1 and F2, so that every key has the same weight
    const int root = (pitchClass >= 6 ? 24 : 36) + pitchClass;
    struct Note { int semitones; double level, cents; };
    const Note notes[] = { { 0, 0.30, 7.0 }, { 12, 0.95, 16.0 }, { 19, 0.62, 20.0 }, { 24, 0.80, 24.0 }, { 31, 0.42, 28.0 }, { 36, 0.26, 32.0 }, { 43, 0.10, 36.0 }, { 48, 0.06, 40.0 } };

    // Each harmonic is a narrow hill of the spectrum with random phases (many voices slightly out of tune with each
    // other, never the same twice) around a steady line that keeps it from fading away.
    std::vector<Bin> l (n), r (n);
    std::mt19937 random (1234u + (unsigned) pitchClass);
    std::uniform_real_distribution<double> any (-M_PI, M_PI);
    for (const auto& note : notes)
    {
        const double f0 = 440.0 * std::pow (2.0, (root + note.semitones - 69) / 12.0);
        for (int h = 1; h <= 24; ++h)
        {
            const double f = f0 * h;
            if (f > std::min (9000.0, sampleRate * 0.45)) break;
            const double tone = 1.0 / std::sqrt (1.0 + std::pow (f / 620.0, 4.0)) + 0.012 / (1.0 + std::pow (f / 4200.0, 4.0)); // dark, with a little air
            const double level = note.level * std::pow ((double) h, -1.35) * tone;
            const double width = std::max (0.25, (std::pow (2.0, note.cents / 1200.0) - 1.0) * f0 * std::pow ((double) h, 0.9)); // Hz
            const int centre = (int) std::lround (f / perBin), reach = (int) std::ceil (3.0 * width / perBin);
            const double wide = std::min (1.0, std::max (0.0, (f - 90.0) / 160.0)); // the low end stays in the middle
            double energy = 0.0;
            for (int k = -reach; k <= reach; ++k) energy += std::exp (-(double) (k * k) * perBin * perBin / (width * width));
            const double hill = level * std::sqrt (0.6 / std::max (1.0e-9, energy)), line = level * std::sqrt (0.4);
            for (int k = -reach; k <= reach; ++k)
            {
                const int bin = centre + k;
                if (bin < 1 || (size_t) bin >= n / 2) continue;
                const double a = hill * std::exp (-0.5 * (double) (k * k) * perBin * perBin / (width * width));
                const double phase = any (random), other = phase + wide * any (random);
                l[(size_t) bin] += Bin ((float) (a * std::cos (phase)), (float) (a * std::sin (phase)));
                r[(size_t) bin] += Bin ((float) (a * std::cos (other)), (float) (a * std::sin (other)));
            }
            const double phase = any (random), other = phase + wide * 0.45 * any (random);
            l[(size_t) centre] += Bin ((float) (line * std::cos (phase)), (float) (line * std::sin (phase)));
            r[(size_t) centre] += Bin ((float) (line * std::cos (other)), (float) (line * std::sin (other)));
        }
    }

    double sum = 0.0;
    auto render = [&] (std::vector<Bin>& x, std::vector<float>& out)
    {
        inverseFft (x);
        out.resize (n);
        for (size_t i = 0; i < n; ++i)
        {
            out[i] = x[i].real();
            sum += (double) out[i] * out[i];
        }
        x.clear();
        x.shrink_to_fit();
    };
    render (l, left);
    render (r, right);
    float peak = 0.0f;
    for (const auto* v : { &left, &right }) for (float s : *v) peak = std::max (peak, std::abs (s));
    const double rms = std::sqrt (sum / (2.0 * (double) n));
    const float gain = (float) std::min (0.158 / std::max (1.0e-9, rms), 0.8 / std::max (1.0e-9, (double) peak)); // -16 dB, as the recorded ones
    for (auto* v : { &left, &right }) for (auto& s : *v) s *= gain;
    return true;
}
} // namespace pbc
