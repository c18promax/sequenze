#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace pbc
{
// High-quality sample-rate converter (windowed sinc, Kaiser window, 512-phase table with linear
// interpolation between phases). Zero latency by design: output sample n is the signal at the
// source time n * ratio, so section positions stay sample-accurate whatever the file's rate.
//
// ratio = sourceRate / destRate (44.1k -> 48k: 0.91875; 48k -> 44.1k: 1.08844; 96k -> 48k: 2.0).
// Stateless: any block can be computed from any position (seeking costs nothing).
class SincResampler
{
public:
    explicit SincResampler (double ratio);

    double ratio() const { return ratio_; }
    int halfTaps() const { return half_; }

    // Inclusive range of source sample indexes needed for output samples [startOut, startOut + count).
    void sourceRange (int64_t startOut, int count, int64_t& first, int64_t& last) const;

    // src holds source samples [srcFirst, srcFirst + srcCount); indexes outside are treated as silence.
    void process (const float* src, int64_t srcFirst, int64_t srcCount,
                  int64_t startOut, int count, float* dst) const;

private:
    static constexpr int phases = 512;

    double ratio_;
    int half_ = 32;
    int taps_ = 64;
    std::shared_ptr<const std::vector<float>> table_; // (phases + 1) rows of taps_ coefficients; one for all with this ratio
};
} // namespace pbc
