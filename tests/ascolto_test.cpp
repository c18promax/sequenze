// The listening app with recorded sentences instead of a microphone: ascolto_test <folder of .f32 + list.txt> <png>
#include <sstream>
#include <map>
#include <mutex>
#include <deque>
#include <functional>
#include <juce_audio_utils/juce_audio_utils.h>
#define private public
#include "../app/ascolto/Ascolto.h"
#undef private

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    juce::ScopedJuceInitialiser_GUI init;
    ui::LookAndFeel look;
    juce::LookAndFeel::setDefaultLookAndFeel (&look);
    int bad = 0;
    {
        ascolto::View v;
        auto pump = [] (int ms) { juce::MessageManager::getInstance()->runDispatchLoopUntil (ms); };
        pump (500);
        v.problem.clear();
        v.keep.setOn (true);
        v.apply();
        for (int i = 0; i < 200 && ! v.listener.ready[ascolto::Small].load(); ++i) pump (50);
        auto check = [&bad] (bool ok, const char* what) { std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what); bad += ok ? 0 : 1; };
        check (v.listener.ready[ascolto::Small].load(), "the model is loaded");

        // through the open microphone: the audio callback, the cut into sentences, the recogniser
        v.listener.rate = 16000.0;
        v.listener.ring.assign (320000, 0.0f);
        v.listener.fifo.setTotalSize (320000);
        v.listener.fifo.reset();
        const juce::File dir (argv[1]);
        const auto files = juce::StringArray::fromLines (dir.getChildFile ("list.txt").loadFileAsString());
        juce::Random r (2);
        auto play = [&] (const std::vector<float>& x)
        {
            for (size_t i = 0; i < x.size(); i += 512)
            {
                const float* p = x.data() + i;
                v.listener.audioDeviceIOCallbackWithContext (&p, 1, nullptr, 0, (int) juce::jmin<size_t> (512, x.size() - i), {});
            }
        };
        auto room = [&] (double s) { std::vector<float> x ((size_t) (s * 16000)); for (auto& y : x) y = 0.002f * (r.nextFloat() * 2 - 1); return x; };
        const int n = juce::jmin (12, files.size());
        for (int k = 0; k < n; ++k)
        {
            juce::MemoryBlock m;
            dir.getChildFile (files[k].upToFirstOccurrenceOf ("\t", false, false)).loadFileAsData (m);
            auto x = room (1.0);
            const auto* f = (const float*) m.getData();
            for (size_t i = 0; i < m.getSize() / 4; ++i) x.push_back (f[i] * 0.4f + 0.002f * (r.nextFloat() * 2 - 1));
            const auto tail = room (1.0);
            x.insert (x.end(), tail.begin(), tail.end());
            play (x);
            for (int i = 0; i < 400 && v.sentences <= k; ++i) pump (50);
        }
        std::printf ("%d sentences played, %d heard, %d commands\n", n, v.sentences, v.commands[ascolto::Small]);
        check (v.sentences == n, "every sentence is cut out of the open microphone, once");
        check (v.commands[ascolto::Small] >= 4, "and some are commands");
        check (ascolto::folder().getNumberOfChildFiles (juce::File::findFiles, "*.wav") > 0 && ascolto::folder().getChildFile ("elenco.csv").existsAsFile(), "takes and list are kept");
        pump (100);
        const auto img = v.createComponentSnapshot (v.getLocalBounds(), true, 2.0f);
        juce::File png (argv[2]);
        png.deleteFile();
        juce::FileOutputStream o (png);
        juce::PNGImageFormat().writeImageToStream (img, o);
    }
    juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
    return bad;
}
