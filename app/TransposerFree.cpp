// The keys with Signalsmith Stretch (MIT: free also in a closed or paid app)
#include "Transposer.h"
#include "Disk.h"
#include <cmath>
#include <signalsmith-stretch.h>

using Stretch = signalsmith::stretch::SignalsmithStretch<float>;

bool Transposer::transposeFile (const juce::File& in, const juce::File& out, int semitones, bool preserveFormants,
                                const std::function<bool (float)>& progress, juce::String& error)
{
    auto reader = disk::openReader (in, 2 << 20);
    if (reader == nullptr || reader->lengthInSamples <= 0)
    {
        error = "impossibile leggere " + in.getFileName();
        return false;
    }

    const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
    const double sr = reader->sampleRate;
    const auto length = reader->lengthInSamples;
    constexpr int block = 8192;
    juce::AudioBuffer<float> inBuf (2, block), outBuf (channels, block);
    auto read = [&] (juce::int64 pos, int n) { reader->read (&inBuf, 0, n, pos, true, channels > 1); }; // silence past the end

    // The whole file through the engine. It hears a little ahead (inputLatency) and answers a little behind
    // (outputLatency): the first is given before starting, the second is thrown away, so every sample stays where it was.
    auto render = [&] (auto&& heard, auto&& made)
    {
        Stretch stretch (1); // (a fixed seed: the same result every time)
        if (preserveFormants) stretch.presetVoice (channels, (float) sr);
        else                  stretch.presetDefault (channels, (float) sr);
        stretch.setTransposeSemitones ((float) semitones, (float) (8000.0 / sr)); // above 8 kHz the timbre is kept
        if (preserveFormants)
            stretch.setFormantFactor (1.0f, true); // the voice keeps its colour, not that of a smaller or bigger singer

        const int ahead = stretch.inputLatency();
        int toDrop = stretch.outputLatency();
        inBuf.setSize (2, juce::jmax (block, ahead), false, false, true);
        read (0, ahead);
        heard (ahead);
        stretch.seek (inBuf.getArrayOfReadPointers(), ahead, 1.0);
        juce::int64 done = 0;
        for (juce::int64 pos = ahead; done < length; pos += block)
        {
            read (pos, block);
            heard (block);
            stretch.process (inBuf.getArrayOfReadPointers(), block, outBuf.getArrayOfWritePointers(), block);
            const int skip = juce::jmin (toDrop, block);
            toDrop -= skip;
            const int keep = (int) juce::jmin ((juce::int64) (block - skip), length - done);
            done += keep;
            if (keep > 0 && ! made (skip, keep, (float) done / (float) length))
                return false;
        }
        return true;
    };
    auto energy = [channels] (const juce::AudioBuffer<float>& b, int start, int n)
    {
        double e = 0.0;
        for (int c = 0; c < channels; ++c) { const double r = b.getRMSLevel (c, start, n); e += r * r * n; }
        return e;
    };

    // First to measure it (it is quick), then to write it: keeping the colour of a voice takes some level away
    double before = 0.0, after = 0.0;
    if (! render ([&] (int n) { before += energy (inBuf, 0, n); },
                  [&] (int start, int n, float p) { after += energy (outBuf, start, n); return progress (p * 0.5f); }))
        return false;
    const float gain = after > 0.0 ? (float) juce::jlimit (0.5, 2.0, std::sqrt (before / after)) : 1.0f;

    out.deleteFile();
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatWriter> writer (flac.createWriterFor (new juce::FileOutputStream (out), sr,
                                                                          (unsigned int) channels, 24, {}, 0));
    if (writer == nullptr)
    {
        error = "impossibile scrivere " + out.getFullPathName();
        return false;
    }
    return render ([] (int) {}, [&] (int start, int n, float p)
    {
        for (int c = 0; c < channels; ++c)
        {
            auto* x = outBuf.getWritePointer (c, start);
            for (int i = 0; i < n; ++i)
            {
                x[i] *= gain;
                if (const float a = std::abs (x[i]); a > 0.9f) // the peaks move with the pitch: rounded, never cut
                    x[i] = std::copysign (0.9f + 0.1f * std::tanh ((a - 0.9f) * 10.0f), x[i]);
            }
        }
        if (! writer->writeFromAudioSampleBuffer (outBuf, start, n))
        {
            error = "disco pieno";
            return false;
        }
        return progress (0.5f + p * 0.5f);
    });
}

bool Transposer::stretchLoop (const juce::AudioBuffer<float>& loop, double sr, int outLength, juce::AudioBuffer<float>& out)
{
    const int ch = loop.getNumChannels(), inLen = loop.getNumSamples();
    if (ch <= 0 || inLen <= 0 || outLength <= 0)
        return false;

    out.setSize (ch, outLength);
    if (inLen == outLength)
    {
        out.makeCopyOf (loop);
        return true;
    }

    // the loop again and again, one whole turn of it is kept: no smearing at the loop point
    Stretch stretch (1);
    stretch.presetDefault (ch, (float) sr);
    const double speed = (double) inLen / (double) outLength;
    const int ahead = stretch.inputLatency(), behind = stretch.outputLatency();
    const int turns = 1 + (behind + outLength - 1) / outLength; // whole turns before the one kept, enough to be settled
    const int total = behind + turns * outLength + outLength;
    const int inTotal = ahead + (int) std::ceil (total * speed) + 1;
    juce::AudioBuffer<float> again (ch, inTotal), all (ch, total);
    for (int c = 0; c < ch; ++c)
        for (int p = 0; p < inTotal; p += inLen)
            again.copyFrom (c, p, loop, c, 0, juce::jmin (inLen, inTotal - p));
    stretch.seek (again.getArrayOfReadPointers(), ahead, speed);

    constexpr int block = 512;
    juce::int64 used = 0;
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        const auto until = (juce::int64) std::llround ((pos + n) * speed); // whole samples that never drift
        std::vector<const float*> from ((size_t) ch);
        std::vector<float*> to ((size_t) ch);
        for (int c = 0; c < ch; ++c)
        {
            from[(size_t) c] = again.getReadPointer (c, ahead + (int) used);
            to[(size_t) c] = all.getWritePointer (c, pos);
        }
        stretch.process (from.data(), (int) (until - used), to.data(), n);
        used = until;
    }
    for (int c = 0; c < ch; ++c)
        out.copyFrom (c, 0, all, c, behind + turns * outLength, outLength);
    return true;
}
