#include "Peaks.h"
#include <algorithm>
#include <cmath>

PeakBuilder::PeakBuilder (juce::StringArray filePaths, std::vector<bool> measure, Callback onDone)
    : juce::Thread ("pbc-peaks"), files (std::move (filePaths)), measureFlags (std::move (measure)), done (std::move (onDone))
{
}

PeakBuilder::~PeakBuilder()
{
    stopThread (3000);
}

void PeakBuilder::run()
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    StemPeaks result;
    std::vector<StemLoudness> loudness;
    constexpr int bucket = 512;
    constexpr int block = bucket * 256;
    juce::AudioBuffer<float> tmp (2, block);

    for (int fileIndex = 0; fileIndex < files.size(); ++fileIndex)
    {
        const auto& path = files[fileIndex];
        if (threadShouldExit())
            return;
        const bool measure = (size_t) fileIndex < measureFlags.size() && measureFlags[(size_t) fileIndex];
        std::unique_ptr<pbc::LoudnessMeter> meter;
        StemLoudness lr;

        auto data = std::make_shared<PeakData>();
        data->samplesPerBucket = bucket;

        std::unique_ptr<juce::AudioFormatReader> r (formats.createReaderFor (juce::File (path)));
        if (r != nullptr && r->lengthInSamples > 0)
        {
            data->sampleRate = r->sampleRate;
            const juce::int64 length = r->lengthInSamples;
            const juce::int64 numBuckets = (length + bucket - 1) / bucket;
            data->minimum.assign ((size_t) numBuckets, 0.0f);
            data->maximum.assign ((size_t) numBuckets, 0.0f);
            const bool stereo = r->numChannels > 1;
            if (measure)
                meter = std::make_unique<pbc::LoudnessMeter> (r->sampleRate, stereo ? 2 : 1);

            for (juce::int64 pos = 0; pos < length && ! threadShouldExit(); pos += block)
            {
                const int n = (int) juce::jmin ((juce::int64) block, length - pos);
                tmp.clear();
                r->read (&tmp, 0, n, pos, true, stereo);
                if (meter != nullptr)
                    meter->process (tmp.getArrayOfReadPointers(), n);
                if (stereo) // fold to mono for the overview
                {
                    tmp.addFrom (0, 0, tmp, 1, 0, n);
                    tmp.applyGain (0, 0, n, 0.5f);
                }

                const float* s = tmp.getReadPointer (0);
                for (int i = 0; i < n; i += bucket)
                {
                    const int count = juce::jmin (bucket, n - i);
                    const auto range = juce::FloatVectorOperations::findMinAndMax (s + i, count);
                    const size_t index = (size_t) ((pos + i) / bucket);
                    data->minimum[index] = range.getStart();
                    data->maximum[index] = range.getEnd();
                }
            }

            float peak = 0.0f;
            for (size_t i = 0; i < data->minimum.size(); ++i)
                peak = juce::jmax (peak, std::abs (data->minimum[i]), std::abs (data->maximum[i]));
            if (peak > 1.0e-6f)
            {
                const float scale = 1.0f / peak;
                for (size_t i = 0; i < data->minimum.size(); ++i)
                {
                    data->minimum[i] *= scale;
                    data->maximum[i] *= scale;
                }
            }
        }

        if (meter != nullptr && ! threadShouldExit())
        {
            lr.lufs = (float) meter->integratedLufs();
            lr.truePeak = (float) meter->truePeakDb();
        }
        loudness.push_back (lr);
        result.push_back (data);
    }

    if (! threadShouldExit() && done)
        done (std::move (result), std::move (loudness));
}
