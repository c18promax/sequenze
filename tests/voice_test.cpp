// Measures the voice commands on recorded phrases: voice_test <model.bin> <folder with 16 kHz raw float files>
// File names: c_..._<command>.f32 for a command ("-" = space, "+" = '), o_... for something else.
#include "VoiceRecognizer.h"
#include "Parts.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>

int main (int argc, char** argv)
{
    if (argc < 3) return 2;
    pbc::Song song; // the parts of a rich song
    for (int part : { pbc::Intro, pbc::Strofa, pbc::PreRitornello, pbc::Ritornello, pbc::Strofa, pbc::Ritornello, pbc::Bridge, pbc::Instrumental, pbc::Finale })
    {
        pbc::Section s;
        s.startBar = (int) song.sections.size() * 8;
        s.lengthBars = 8;
        song.sections.push_back (s);
        pbc::setSectionPart (song, (int) song.sections.size() - 1, part);
    }
    const auto vocabulary = pbc::voiceVocabulary (song);
    VoiceRecognizer r;
    if (! r.load (argv[1])) { std::printf ("model not loaded\n"); return 1; }

    std::vector<std::filesystem::path> files;
    for (const auto& e : std::filesystem::directory_iterator (argv[2])) if (e.path().extension() == ".f32") files.push_back (e.path());
    std::sort (files.begin(), files.end());
    int commands = 0, right = 0, wrong = 0, nearest = 0, other = 0, fired = 0;
    double ms = 0.0;
    for (const auto& f : files)
    {
        std::ifstream in (f, std::ios::binary);
        std::vector<char> raw ((std::istreambuf_iterator<char> (in)), {});
        std::vector<float> x (raw.size() / 4);
        std::copy (raw.begin(), raw.begin() + (long) (x.size() * 4), reinterpret_cast<char*> (x.data()));
        const auto t0 = std::chrono::steady_clock::now();
        const auto a = r.recognise (x, vocabulary, 2);
        ms += std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        const auto name = f.stem().string();
        auto want = name.substr (name.rfind ('_') + 1);
        for (auto& c : want) c = c == '-' ? ' ' : c == '+' ? '\'' : (char) std::tolower ((unsigned char) c);
        auto is = [&] (int c) { if (c < 0) return false; const auto& p = vocabulary[(size_t) c].phrases; return std::find (p.begin(), p.end(), want) != p.end(); };
        const bool command = name[0] == 'c';
        if (command) { ++commands; right += is (a.command); wrong += a.command >= 0 && ! is (a.command); nearest += is (a.nearest); }
        else { ++other; fired += a.command >= 0; }
        if (command ? ! is (a.command) : a.command >= 0)
            std::printf ("  %-34s -> %-24s heard \"%s\" below %.1f margin %.1f\n", name.c_str(), a.command >= 0 ? vocabulary[(size_t) a.command].phrases[0].c_str() : "(niente)",
                         a.heard.c_str(), a.below, a.margin);
    }
    std::printf ("%d phrases to choose from. Commands: %d of %d done, %d wrong (nearest right: %d). Other sentences: %d of %d started something. %.0f ms each\n",
                 (int) vocabulary.size(), right, commands, wrong, nearest, fired, other, files.empty() ? 0.0 : ms / (double) files.size());
    return 0;
}
