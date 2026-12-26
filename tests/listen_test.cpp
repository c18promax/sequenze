// The free voice commands on recorded sentences: listen_test <model.bin> <name> <hint 0/1> <folder of .f32 at 16 kHz + list.txt>
// list.txt: file <tab> what is expected (describe()), empty = nothing <tab> the sentence
#include "VoiceIntent.h"
#include "VoiceRecognizer.h"
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

int main (int argc, char** argv)
{
    if (argc < 5) return 2;
    VoiceRecognizer r;
    if (! r.load (argv[1])) return 1;
    const std::string name = argv[2], dir = argv[4];
    const char mode = argv[3][0]; // 0 no hint, 1 commands in the hint, 2 the name only, +3 = heard again without a hint
    const std::string hint = mode == '2' || mode == '5' || mode == '6' ? "Ok " + name + ". " + name + ", " + name + "." : mode == '1' || mode == '4' ? "Ok " + name + ", andiamo al coro. " + name + ", torniamo alla strofa. Al bridge, al pre coro, all'intro, allo strumentale." : "";
    std::ifstream list (dir + "/list.txt");
    std::string line;
    int n = 0, right = 0, wrong = 0, heardName = 0, other = 0, fired = 0, nameInOther = 0;
    double ms = 0.0;
    while (std::getline (list, line))
    {
        std::istringstream s (line);
        std::string file, want, said;
        std::getline (s, file, '\t'); std::getline (s, want, '\t'); std::getline (s, said);
        std::ifstream in (dir + "/" + file, std::ios::binary);
        std::vector<char> raw ((std::istreambuf_iterator<char> (in)), {});
        std::vector<float> x (raw.size() / 4);
        std::copy (raw.begin(), raw.begin() + (long) (x.size() * 4), reinterpret_cast<char*> (x.data()));
        const auto t0 = std::chrono::steady_clock::now();
        const auto text = r.transcribe (x, hint, 2);
        ms += std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
        auto i = pbc::parseVoiceIntent (text, name);
        if (mode == '6') // as the app does
        {
            std::string t;
            i = listenForCommand (r, x, name, 2, t);
        }
        if (i.named && want.empty()) ++nameInOther;
        if (i.understood && (mode == '4' || mode == '5'))
        {
            const auto again = pbc::parseVoiceIntent (name + ", " + r.transcribe (x, "", 2), name);
            if (! again.understood || again.command.action != i.command.action || again.command.part != i.command.part) i.understood = false;
        }
        const auto got = i.understood ? pbc::describe (i) : std::string();
        if (want.empty()) { ++other; fired += ! got.empty(); }
        else { ++n; right += got == want; wrong += ! got.empty() && got != want; heardName += i.named; }
        if (got != want || getenv ("ALL")) std::printf ("  %-44s ->%s  [%s]\n", said.c_str(), text.c_str(), got.c_str());
    }
    std::printf ("%s hint %s: %d of %d done, %d wrong, name heard %d. Other sentences: %d of %d started something (name in %d). %.0f ms each\n", name.c_str(), argv[3], right, n, wrong, heardName, fired, other, nameInOther, ms / std::max (1, n + other));
    return 0;
}
