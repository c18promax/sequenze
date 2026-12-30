// One file through the engine of the keys, to listen to it and to measure it.
// pitch_tool key <in> <out.flac> <semitones> <voice 0/1>   |   pitch_tool loop <in> <out.wav> <length in samples>
#include "Transposer.h"
#include <cstdio>

int main (int argc, char** argv)
{
    if (argc < 5) return 2;
    const juce::String what (argv[1]);
    const juce::File in (argv[2]), out (argv[3]);
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    if (what == "key")
    {
        juce::String error;
        if (! Transposer::transposeFile (in, out, std::atoi (argv[4]), argc > 5 && std::atoi (argv[5]) != 0, [] (float) { return true; }, error))
            return std::printf ("%s\n", error.toRawUTF8()), 1;
    }
    else
    {
        juce::AudioFormatManager fm; fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (in));
        if (r == nullptr) return 1;
        juce::AudioBuffer<float> a ((int) r->numChannels, (int) r->lengthInSamples), b;
        r->read (&a, 0, a.getNumSamples(), 0, true, true);
        if (! Transposer::stretchLoop (a, r->sampleRate, std::atoi (argv[4]), b)) return 1;
        out.deleteFile();
        std::unique_ptr<juce::AudioFormatWriter> w (juce::WavAudioFormat().createWriterFor (new juce::FileOutputStream (out), r->sampleRate, (unsigned) b.getNumChannels(), 24, {}, 0));
        w->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }
    std::printf ("%.2f s\n", (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0);
    return 0;
}
