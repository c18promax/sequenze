#include "Resampler.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#if defined (__SSE2__) || defined (_M_X64)
 #include <emmintrin.h>
#elif defined (__ARM_NEON) || defined (_M_ARM64)
 #include <arm_neon.h>
#endif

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

// The sums of s * c0 and s * c1, four products at a time: nearly all the work of a conversion is here
inline void products (const float* s, const float* c0, const float* c1, int n, float& sum0, float& sum1)
{
    int k = 0;
   #if defined (__SSE2__) || defined (_M_X64)
    __m128 a = _mm_setzero_ps(), b = a, c = a, d = a;
    for (; k + 8 <= n; k += 8)
    {
        const __m128 x = _mm_loadu_ps (s + k), y = _mm_loadu_ps (s + k + 4);
        a = _mm_add_ps (a, _mm_mul_ps (x, _mm_loadu_ps (c0 + k)));
        b = _mm_add_ps (b, _mm_mul_ps (y, _mm_loadu_ps (c0 + k + 4)));
        c = _mm_add_ps (c, _mm_mul_ps (x, _mm_loadu_ps (c1 + k)));
        d = _mm_add_ps (d, _mm_mul_ps (y, _mm_loadu_ps (c1 + k + 4)));
    }
    alignas (16) float t0[4], t1[4];
    _mm_store_ps (t0, _mm_add_ps (a, b));
    _mm_store_ps (t1, _mm_add_ps (c, d));
    sum0 = (t0[0] + t0[1]) + (t0[2] + t0[3]);
    sum1 = (t1[0] + t1[1]) + (t1[2] + t1[3]);
   #elif defined (__ARM_NEON) || defined (_M_ARM64)
    float32x4_t a = vdupq_n_f32 (0.0f), b = a, c = a, d = a;
    for (; k + 8 <= n; k += 8)
    {
        const float32x4_t x = vld1q_f32 (s + k), y = vld1q_f32 (s + k + 4);
        a = vfmaq_f32 (a, x, vld1q_f32 (c0 + k));
        b = vfmaq_f32 (b, y, vld1q_f32 (c0 + k + 4));
        c = vfmaq_f32 (c, x, vld1q_f32 (c1 + k));
        d = vfmaq_f32 (d, y, vld1q_f32 (c1 + k + 4));
    }
    sum0 = vaddvq_f32 (vaddq_f32 (a, b));
    sum1 = vaddvq_f32 (vaddq_f32 (c, d));
   #else
    sum0 = sum1 = 0.0f;
   #endif
    for (; k < n; ++k)
    {
        sum0 += s[k] * c0[k];
        sum1 += s[k] * c1[k];
    }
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

    // it takes some milliseconds, and a song asks for the same one twice for every track
    static std::mutex lock;
    static std::map<double, std::shared_ptr<const std::vector<float>>> known; // (as many as the pairs of rates met: a few)
    const std::lock_guard<std::mutex> l (lock);
    if (const auto it = known.find (ratio_); it != known.end()) { table_ = it->second; return; }
    auto made = std::make_shared<std::vector<float>> (static_cast<size_t> (phases + 1) * static_cast<size_t> (taps_), 0.0f);
    auto& table = *made;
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
            table[static_cast<size_t> (p) * static_cast<size_t> (taps_) + static_cast<size_t> (k)]
                = static_cast<float> (row[static_cast<size_t> (k)] / sum);
    }
    table_ = made;
    known[ratio_] = table_;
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

        const float* c0 = table_->data() + static_cast<size_t> (idx) * taps;
        const float* c1 = c0 + taps;
        const int64_t base = static_cast<int64_t> (i0) - (half_ - 1) - srcFirst; // buffer index of tap 0

        float a0 = 0.0f, a1 = 0.0f;
        if (base >= 0 && base + taps_ <= srcCount)
        {
            products (src + base, c0, c1, taps_, a0, a1);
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
