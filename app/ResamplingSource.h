#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include "Resampler.h"

// Stands in for a file that is not there (a disk left at home): the song plays without that track.
class SilentReader : public juce::AudioFormatReader
{
public:
    explicit SilentReader (double rate) : juce::AudioFormatReader (nullptr, "silent")
    {
        sampleRate = rate;
        bitsPerSample = 32;
        usesFloatingPointData = true;
        numChannels = 1;
        lengthInSamples = (juce::int64) rate; // not 0: a stream with no length is never "ready", and jumps would wait for it
    }
    bool readSamples (int* const* dest, int numDest, int offset, juce::int64, int n) override
    {
        for (int ch = 0; ch < numDest; ++ch)
            if (dest[ch] != nullptr)
                juce::zeromem (dest[ch] + offset, (size_t) n * sizeof (int));
        return true;
    }
};

// Reads an audio file (any format JUCE can open) and delivers it at the sample rate the device
// is running at. Positions and lengths are expressed in OUTPUT samples, so the rest of the engine
// never needs to know the file's own rate. When the rates already match it is a plain pass-through.
class ResamplingSource : public juce::PositionableAudioSource
{
public:
    ResamplingSource (juce::AudioFormatReader* readerToOwn, int channelsWanted)
        : reader (readerToOwn), numCh (channelsWanted), fileRate (readerToOwn->sampleRate) {}

    double fileSampleRate() const { return fileRate; }

    void prepareToPlay (int, double deviceRate) override
    {
        destRate = deviceRate;
        if (std::abs (fileRate - deviceRate) < 0.5)
            resampler.reset();
        else
            resampler = std::make_unique<pbc::SincResampler> (fileRate / deviceRate);
    }
    void releaseResources() override {}

    void setNextReadPosition (juce::int64 p) override { readPos = p; }
    juce::int64 getNextReadPosition() const override { return readPos; }
    bool isLooping() const override { return false; }
    void setLooping (bool) override {}

    juce::int64 getTotalLength() const override
    {
        const auto n = reader->lengthInSamples;
        return resampler ? (juce::int64) std::floor ((double) n / resampler->ratio()) : n;
    }

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        const int n = info.numSamples;
        auto* buf = info.buffer;

        if (! resampler)
        {
            readRaw (*buf, info.startSample, readPos, n);
        }
        else
        {
            int64_t first = 0, last = 0;
            resampler->sourceRange (readPos, n, first, last);
            const int srcCount = (int) (last - first + 1);
            scratch.setSize (numCh, srcCount, false, false, true);
            readRaw (scratch, 0, first, srcCount);

            for (int ch = 0; ch < buf->getNumChannels(); ++ch)
                resampler->process (scratch.getReadPointer (juce::jmin (ch, numCh - 1)), first, srcCount,
                                    readPos, n, buf->getWritePointer (ch, info.startSample));
        }
        readPos += n;
    }

private:
    // Reads [start, start+n) of the file into dest (silence outside the file, mono duplicated).
    void readRaw (juce::AudioBuffer<float>& dest, int destStart, juce::int64 start, int n)
    {
        const juce::int64 len = reader->lengthInSamples;
        const int skipFront = (int) juce::jlimit<juce::int64> (0, n, -start);
        const juce::int64 s = juce::jmax<juce::int64> (0, start);
        const int avail = (int) juce::jlimit<juce::int64> (0, n - skipFront, len - s);

        for (int ch = 0; ch < dest.getNumChannels(); ++ch)
            juce::FloatVectorOperations::clear (dest.getWritePointer (ch, destStart), n);

        if (avail <= 0)
            return;

        const int fileCh = (int) reader->numChannels;
        tmp.setSize (juce::jmax (fileCh, 1), avail, false, false, true);
        reader->read (&tmp, 0, avail, s, true, true);

        for (int ch = 0; ch < dest.getNumChannels(); ++ch)
            juce::FloatVectorOperations::copy (dest.getWritePointer (ch, destStart + skipFront),
                                               tmp.getReadPointer (juce::jmin (ch, fileCh - 1)), avail);
    }

    std::unique_ptr<juce::AudioFormatReader> reader;
    int numCh;
    double fileRate;
    double destRate = 0.0;
    std::unique_ptr<pbc::SincResampler> resampler;
    juce::int64 readPos = 0;
    juce::AudioBuffer<float> scratch, tmp;
};
