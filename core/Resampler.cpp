#include "Resampler.h"
#include <algorithm>
#include <cmath>

namespace pbc
{
namespace
{
double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    const double q = x * x * 0.25;
    for (int k = 1; k < 60; ++k)
    {
        term *= q / ((double) k * (double) k);
        sum += term;
        if (term < sum * 1.0e-16)
            break;
    }
    return sum;
}
} // namespace

SincResampler::SincResampler (double ratio) : ratio_ (ratio > 0.0 ? ratio : 1.0)
{
    constexpr double pi = 3.14159265358979323846;
    constexpr double beta = 7.5;     // Kaiser window: about -75 dB stop band
    constexpr double edge = 0.93;    // pass band edge, as a fraction of the lower of the two Nyquist frequencies

    const double cutoff = edge * std::min (1.0, 1.0 / ratio_); // in units of the source Nyquist
    half_ = static_cast<int> (std::ceil (32.0 * std::max (1.0, ratio_)));
    taps_ = 2 * half_;

    table_.assign (static_cast<size_t> (phases + 1) * static_cast<size_t> (taps_), 0.0f);
    const double i0Beta = besselI0 (beta);

    for (int p = 0; p <= phases; ++p)
    {
        const double frac = static_cast<double> (p) / phases;
        std::vector<double> row (static_cast<size_t> (taps_));
        double sum = 0.0;

        for (int k = 0; k < taps_; ++k)
        {
            const double d = static_cast<double> (k - (half_ - 1)) - frac; // source sample minus interpolation point
            const double x = d / static_cast<double> (half_);
            double w = 0.0;
            if (std::abs (x) < 1.0)
                w = besselI0 (beta * std::sqrt (1.0 - x * x)) / i0Beta;

            const double arg = pi * cutoff * d;
            const double s = std::abs (arg) < 1.0e-12 ? 1.0 : std::sin (arg) / arg;
            row[static_cast<size_t> (k)] = cutoff * s * w;
            sum += row[static_cast<size_t> (k)];
        }

        for (int k = 0; k < taps_; ++k) // unity gain at DC for every phase
            table_[static_cast<size_t> (p) * static_cast<size_t> (taps_) + static_cast<size_t> (k)]
                = static_cast<float> (row[static_cast<size_t> (k)] / sum);
    }
}

void SincResampler::sourceRange (int64_t startOut, int count, int64_t& first, int64_t& last) const
{
    first = static_cast<int64_t> (std::floor (static_cast<double> (startOut) * ratio_)) - (half_ - 1);
    last = static_cast<int64_t> (std::floor (static_cast<double> (startOut + count - 1) * ratio_)) + half_;
}

void SincResampler::process (const float* src, int64_t srcFirst, int64_t srcCount,
                             int64_t startOut, int count, float* dst) const
{
    const size_t taps = static_cast<size_t> (taps_);

    for (int n = 0; n < count; ++n)
    {
        const double pos = static_cast<double> (startOut + n) * ratio_;
        const double i0 = std::floor (pos);
        const double q = (pos - i0) * phases;
        const int idx = std::min (phases - 1, static_cast<int> (q));
        const float w = static_cast<float> (q - idx);

        const float* c0 = table_.data() + static_cast<size_t> (idx) * taps;
        const float* c1 = c0 + taps;
        const int64_t base = static_cast<int64_t> (i0) - (half_ - 1) - srcFirst; // buffer index of tap 0

        float a0 = 0.0f, a1 = 0.0f;
        if (base >= 0 && base + taps_ <= srcCount)
        {
            const float* s = src + base;
            for (int k = 0; k < taps_; ++k)
            {
                a0 += s[k] * c0[k];
                a1 += s[k] * c1[k];
            }
        }
        else
        {
            for (int k = 0; k < taps_; ++k)
            {
                const int64_t b = base + k;
                if (b < 0 || b >= srcCount)
                    continue;
                a0 += src[b] * c0[k];
                a1 += src[b] * c1[k];
            }
        }
        dst[n] = a0 + w * (a1 - a0);
    }
}
} // namespace pbc
