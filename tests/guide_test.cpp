// The parts found in a guide track, with the real model: guide_test <model.bin> <name>...
// For each <name>: <name>_click.wav, <name>_guide.wav and <name>.txt ("bpm num den", then "bar part" for each part called)
#include "GuideAnalyzer.h"
#include "Parts.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

int main (int argc, char** argv)
{
    int wrongTotal = 0;
    for (int a = 2; a < argc; ++a)
    {
        const juce::String base (argv[a]);
        std::ifstream in ((base + ".txt").toStdString());
        double bpm = 0.0;
        int num = 4, den = 4, bar = 0, part = 0;
        in >> bpm >> num >> den;
        std::vector<pbc::CueMark> want;
        while (in >> bar >> part) want.push_back ({ bar, part, 0.0 });

        GuideAnalyzer::Result r;
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        GuideAnalyzer g ("x", juce::File (base + "_click.wav"), juce::File (base + "_guide.wav"), juce::File (argv[1]), getenv ("GUIDE_LANGUAGE") != nullptr ? getenv ("GUIDE_LANGUAGE") : "auto",
                         [&r] (GuideAnalyzer::Result done) { r = std::move (done); });
        g.setMeter ({ num, den }, bpm);
        g.run();
        const double sec = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        auto marks = pbc::cueMarksFromPhrases (r.phrases, r.texts, r.tempo);
        const int shift = (int) std::lround (-r.tempo.secondsToBar (0.0)); // the list counts the bars from the start of the file
        for (auto& m : marks) m.bar += shift;

        if (getenv ("WORDS") != nullptr)
            for (size_t i = 0; i < r.phrases.size(); ++i)
                std::printf ("   %7.2f-%7.2f last %7.2f  bar %6.2f  \"%s\"\n", r.phrases[i].start, r.phrases[i].end, r.phrases[i].lastWord,
                             r.tempo.secondsToBar (r.phrases[i].start) + 1.0, i < r.texts.size() ? r.texts[i].c_str() : "");

        int right = 0, unnamed = 0, extra = 0;
        for (const auto& m : marks)
        {
            bool found = false, named = false;
            for (const auto& w : want)
                if (w.bar == m.bar) { found = true; named = w.part == m.part; }
            right += named;
            unnamed += found && ! named;
            extra += ! found;
            if (! named) std::printf ("   bar %d: %s%s\n", m.bar + 1, m.part >= 0 ? pbc::partInfo (m.part).name : "Parte", found ? " (another name)" : " (no part there)");
        }
        for (const auto& w : want)
        {
            bool found = false;
            for (const auto& m : marks) found = found || m.bar == w.bar;
            if (! found) std::printf ("   bar %d: %s missing\n", w.bar + 1, pbc::partInfo (w.part).name);
        }
        const int missing = (int) want.size() - right - unnamed;
        wrongTotal += missing + unnamed + extra;
        std::printf ("%-12s %d parts: %d right, %d with another name, %d missing, %d too many   (grid %.2f BPM, bar 1 at %.3f, %.1f s) %s\n",
                     juce::File (base).getFileName().toRawUTF8(), (int) want.size(), right, unnamed, missing, extra,
                     r.tempo.initialBpm(), r.tempo.firstBarSeconds(), sec, r.note.toRawUTF8());
    }
    return wrongTotal == 0 ? 0 : 1;
}
