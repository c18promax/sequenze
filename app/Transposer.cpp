#include "Transposer.h"
#include <cmath>
#include <rubberband/RubberBandStretcher.h>

Transposer::Transposer (Job j, Done onDone) : juce::Thread ("pbc-transpose"), job (std::move (j)), done (std::move (onDone)) {}

Transposer::~Transposer()
{
    stopThread (10000);
}

bool Transposer::transposeFile (const juce::File& in, const juce::File& out, int semitones, bool preserveFormants,
                                const std::function<bool (float)>& progress, juce::String& error)
{
    using RubberBand::RubberBandStretcher;

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (in));
    if (reader == nullptr || reader->lengthInSamples <= 0)
    {
        error = "impossibile leggere " + in.getFileName();
        return false;
    }

    const int channels = juce::jlimit (1, 2, (int) reader->numChannels);
    const double sr = reader->sampleRate;
    const auto length = reader->lengthInSamples;
    constexpr int block = 8192;

    RubberBandStretcher::Options options = RubberBandStretcher::OptionProcessOffline
                                         | RubberBandStretcher::OptionEngineFiner
                                         | RubberBandStretcher::OptionChannelsTogether;
    if (preserveFormants)
        options |= RubberBandStretcher::OptionFormantPreserved;

    RubberBandStretcher rb ((size_t) sr, (size_t) channels, options, 1.0, std::pow (2.0, semitones / 12.0));
    rb.setExpectedInputDuration ((size_t) length);
    rb.setMaxProcessSize (block);

    juce::AudioBuffer<float> inBuf (2, block), outBuf (channels, block);

    // pass 1: study (offline mode looks at the whole file first)
    for (juce::int64 pos = 0; pos < length; pos += block)
    {
        const int n = (int) juce::jmin ((juce::int64) block, length - pos);
        reader->read (&inBuf, 0, n, pos, true, channels > 1);
        rb.study (inBuf.getArrayOfReadPointers(), (size_t) n, pos + n >= length);
        if (! progress (0.25f * (float) (pos + n) / (float) length))
            return false;
    }

    out.deleteFile();
    juce::FlacAudioFormat flac;
    std::unique_ptr<juce::AudioFormatWriter> writer (flac.createWriterFor (new juce::FileOutputStream (out), sr,
                                                                          (unsigned int) channels, 24, {}, 0));
    if (writer == nullptr)
    {
        error = "impossibile scrivere " + out.getFullPathName();
        return false;
    }

    juce::int64 written = 0;
    auto drain = [&]
    {
        int avail;
        while ((avail = rb.available()) > 0 && written < length)
        {
            const int n = juce::jmin (avail, block);
            rb.retrieve (outBuf.getArrayOfWritePointers(), (size_t) n);
            const int keep = (int) juce::jmin ((juce::int64) n, length - written); // same length as the original
            writer->writeFromAudioSampleBuffer (outBuf, 0, keep);
            written += keep;
        }
    };

    // pass 2: process
    for (juce::int64 pos = 0; pos < length; pos += block)
    {
        const int n = (int) juce::jmin ((juce::int64) block, length - pos);
        reader->read (&inBuf, 0, n, pos, true, channels > 1);
        rb.process (inBuf.getArrayOfReadPointers(), (size_t) n, pos + n >= length);
        drain();
        if (! progress (0.25f + 0.75f * (float) (pos + n) / (float) length))
            return false;
    }
    drain();

    if (written < length) // pad the tail so positions stay identical
    {
        outBuf.clear();
        while (written < length)
        {
            const int n = (int) juce::jmin ((juce::int64) block, length - written);
            writer->writeFromAudioSampleBuffer (outBuf, 0, n);
            written += n;
        }
    }
    return true;
}

bool Transposer::stretchLoop (const juce::AudioBuffer<float>& loop, double sr, int outLength, juce::AudioBuffer<float>& out)
{
    using RubberBand::RubberBandStretcher;
    const int ch = loop.getNumChannels(), inLen = loop.getNumSamples();
    if (ch <= 0 || inLen <= 0 || outLength <= 0)
        return false;

    out.setSize (ch, outLength);
    if (inLen == outLength)
    {
        out.makeCopyOf (loop);
        return true;
    }

    // three copies in a row, the middle one is kept: no smearing at the loop point
    juce::AudioBuffer<float> in3 (ch, inLen * 3);
    for (int k = 0; k < 3; ++k)
        for (int c = 0; c < ch; ++c)
            in3.copyFrom (c, k * inLen, loop, c, 0, inLen);

    const double ratio = (double) outLength / (double) inLen;
    RubberBandStretcher rb ((size_t) sr, (size_t) ch, RubberBandStretcher::OptionProcessOffline | RubberBandStretcher::OptionEngineFiner,
                            ratio, 1.0);
    rb.setExpectedInputDuration ((size_t) (inLen * 3));
    const int block = 8192;
    rb.setMaxProcessSize (block);
    juce::AudioBuffer<float> all (ch, outLength * 3 + 8192);
    all.clear();
    int got = 0;
    auto drain = [&]
    {
        int avail;
        while ((avail = rb.available()) > 0)
        {
            const int room = all.getNumSamples() - got;
            const int n = juce::jmin (avail, juce::jmax (1, room));
            std::vector<float*> ptr ((size_t) ch);
            juce::AudioBuffer<float> sink;
            if (room <= 0) { sink.setSize (ch, n); for (int c = 0; c < ch; ++c) ptr[(size_t) c] = sink.getWritePointer (c); }
            else for (int c = 0; c < ch; ++c) ptr[(size_t) c] = all.getWritePointer (c, got);
            rb.retrieve (ptr.data(), (size_t) n);
            if (room > 0) got += n;
        }
    };
    for (int pass = 0; pass < 2; ++pass)
        for (int pos = 0; pos < inLen * 3; pos += block)
        {
            const int n = juce::jmin (block, inLen * 3 - pos);
            std::vector<const float*> ptr ((size_t) ch);
            for (int c = 0; c < ch; ++c) ptr[(size_t) c] = in3.getReadPointer (c, pos);
            if (pass == 0) rb.study (ptr.data(), (size_t) n, pos + n >= inLen * 3);
            else { rb.process (ptr.data(), (size_t) n, pos + n >= inLen * 3); drain(); }
        }
    drain();
    for (int c = 0; c < ch; ++c)
        out.copyFrom (c, 0, all, c, outLength, outLength);
    return true;
}

void Transposer::run()
{
    juce::StringArray outputs;
    int total = 0;
    for (auto& f : job.inputs)
        total += f.existsAsFile() ? 1 : 0;

    if (! job.outFolder.createDirectory())
    {
        if (done) done (false, "Impossibile creare la cartella " + job.outFolder.getFullPathName(), {});
        return;
    }

    int finished = 0;
    for (int i = 0; i < job.inputs.size(); ++i)
    {
        if (! job.inputs[i].existsAsFile())
        {
            outputs.add ({});
            continue;
        }

        const auto out = job.outFolder.getChildFile (juce::File::createLegalFileName (job.outputNames[i]) + ".flac");
        juce::String error;
        const bool ok = transposeFile (job.inputs[i], out, job.semitones, job.formants[i],
                                       [this, finished, total] (float p)
                                       {
                                           progressValue = ((float) finished + p) / (float) juce::jmax (1, total);
                                           return ! threadShouldExit();
                                       },
                                       error);
        if (! ok)
        {
            job.outFolder.deleteRecursively();
            if (done && ! threadShouldExit()) // cancelled: the owner already knows (and may have started another one)
                done (false, "Errore: " + error, {});
            return;
        }
        outputs.add (out.getFullPathName());
        ++finished;
    }

    progressValue = 1.0f;
    if (done) done (true, juce::String (finished) + " tracce trasposte", outputs);
}
