#include "VoiceIntent.h"
#include "Parts.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace pbc
{
namespace
{
using Words = std::vector<std::string>;

Words split (const std::string& text) // lower case, no accents, no punctuation
{
    Words w;
    std::string now;
    auto close = [&] { if (! now.empty()) w.push_back (now); now.clear(); };
    for (size_t i = 0; i < text.size(); ++i)
    {
        const auto c = (unsigned char) text[i];
        if (c == 0xc3 && i + 1 < text.size()) // UTF-8: a with grave...
        {
            const auto d = (unsigned char) (text[++i] | 0x20);
            now += d >= 0xa0 && d <= 0xa5 ? 'a' : d >= 0xa8 && d <= 0xab ? 'e' : d >= 0xac && d <= 0xaf ? 'i' : d >= 0xb2 && d <= 0xb6 ? 'o' : 'u';
        }
        else if (std::isalnum (c)) now += (char) std::tolower (c);
        else close(); // also apostrophes: "all'intro" = "all", "intro"
    }
    close();
    return w;
}

int distance (const std::string& a, const std::string& b)
{
    std::vector<int> row (b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) row[j] = (int) j;
    for (size_t i = 1; i <= a.size(); ++i)
    {
        int diagonal = row[0];
        row[0] = (int) i;
        for (size_t j = 1; j <= b.size(); ++j)
        {
            const int up = row[j];
            row[j] = std::min ({ up + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1) });
            diagonal = up;
        }
    }
    return row[b.size()];
}

bool alike (const std::string& said, const std::string& want) // long words may have a wrong letter
{
    if (said == want) return true;
    return want.size() >= 5 && said.size() >= 4 && distance (said, want) <= (want.size() >= 8 ? 2 : 1);
}

bool any (const std::string& w, std::initializer_list<const char*> list)
{
    for (const auto* l : list) if (w == l) return true;
    return false;
}

// the part named at word i, and how many words it takes (0 = none)
int partAt (const Words& w, size_t i, size_t& used)
{
    used = 1;
    const auto& a = w[i];
    const std::string b = i + 1 < w.size() ? w[i + 1] : std::string();
    const bool chorusNext = any (b, { "coro", "ritornello", "chorus" });
    if (any (a, { "pre", "pree" }) && chorusNext) { used = 2; return PreRitornello; }
    if (a == "post" && chorusNext) { used = 2; return PostChorus; }
    if (any (a, { "coro", "cori", "chorus", "cor", "corro", "cuoro", "scoro" }) || alike (a, "ritornello")) return Ritornello;
    if (alike (a, "precoro") || a == "precorro" || alike (a, "preritornello")) return PreRitornello;
    if (alike (a, "postcoro")) return PostChorus;
    if (any (a, { "intro", "introduzione" })) return Intro;
    if (alike (a, "strofa") || any (a, { "verso", "verse" })) return Strofa;
    if (any (a, { "ponte", "bridge", "bridg", "brige", "brigge", "brid" })) return Bridge;
    if (alike (a, "strumentale")) return Instrumental;
    if (alike (a, "interludio")) return Interludio;
    if (any (a, { "assolo" })) return Assolo;
    if (a == "tag") return Tag;
    if (a == "vamp") return Vamp;
    if (any (a, { "refrain", "refren" })) return Refrain;
    if (alike (a, "finale") || (a == "fine" && i > 0 && w[i - 1] == "alla")) return Finale;
    if (a == "outro") return Outro;
    used = 0;
    return -1;
}

bool begins (const std::string& w, const char* with) { return w.rfind (with, 0) == 0; }

int numberOf (const std::string& w)
{
    static const char* const m[][4] = { { "primo", "prima", "uno", "1" }, { "secondo", "seconda", "due", "2" }, { "terzo", "terza", "tre", "3" },
                                        { "quarto", "quarta", "quattro", "4" }, { "quinto", "quinta", "cinque", "5" } };
    for (int n = 0; n < 5; ++n)
        for (const auto* s : m[n]) if (w == s) return n + 1;
    return 0;
}
} // namespace

VoiceIntent parseVoiceIntent (const std::string& text, const std::string& name)
{
    VoiceIntent r;
    auto all = split (text);
    const auto wanted = split (name);
    // a small recogniser gets stuck and says the same thing over and over: once is enough
    for (size_t p = 2; p <= all.size() / 2; ++p)
        for (size_t i = 0; i + 2 * p <= all.size(); ++i)
            if (std::equal (all.begin() + (long) i, all.begin() + (long) (i + p), all.begin() + (long) (i + p)))
                all.resize (i + p);
    if (wanted.empty()) return r;

    // the last time the name was said: "regia... no, regia, andiamo al bridge"
    size_t after = 0;
    for (size_t i = 0; i + wanted.size() <= all.size(); ++i)
    {
        bool here = true;
        for (size_t j = 0; j < wanted.size() && here; ++j) here = alike (all[i + j], wanted[j]);
        if (! here) continue;
        // "la regia ha detto": somebody talks about it, not to it
        if (i > 0 && any (all[i - 1], { "la", "alla", "della", "in", "dalla", "una", "nella", "il", "al", "del" })) continue;
        r.named = true;
        after = i + wanted.size();
    }
    if (! r.named) return r;
    const Words w (all.begin() + (long) after, all.end());
    for (const auto& x : w) r.words += std::none_of (wanted.begin(), wanted.end(), [&x] (const std::string& n) { return alike (x, n); }) && x != "ok" ? 1 : 0;
    if (w.empty() || w.size() > 14) return r; // nothing, or a speech

    for (const auto& x : w)
        if (any (x, { "non", "niente", "senza", "aspetta", "aspettiamo" })) return r; // in doubt, nothing

    auto has = [&w] (std::initializer_list<const char*> list) { for (const auto& x : w) if (any (x, list)) return true; return false; };
    const bool again = has ({ "ancora", "ripeti", "ripetiamo", "ripetere", "rifai", "rifacciamo", "rifare", "nuovo", "nuova", "nuovamente", "ricantiamo", "riandiamo", "riandare", "rivai", "altra", "altro" })
        || std::any_of (w.begin(), w.end(), [] (const std::string& x) { return begins (x, "ripet") || begins (x, "rifac"); });
    const bool go = again || has ({ "vai", "andiamo", "andate", "andare", "torna", "torniamo", "tornare", "ritorniamo", "ritorna", "passa", "passiamo", "salta", "saltiamo", "fai", "facciamo",
                                    "fare", "riprendi", "riprendiamo", "canta", "cantiamo", "porta", "portaci", "adesso", "ora", "dopo", "subito",
                                    "pronti", "pronte", "pronto", "preparatevi", "prepariamoci", "prepara", "ritornare", "ripartiamo", "ripartire", "rientriamo", "va" });
    auto done = [&r] (VoiceCommand::Action a, bool risky = false) { r.command.action = a; r.risky = risky; r.understood = true; return r; };

    const bool music = has ({ "musica", "sequenza", "basi", "base", "tracce" });
    if (has ({ "canzone", "brano", "canto" }) && has ({ "prossima", "prossimo", "successiva", "successivo" })) return done (VoiceCommand::Action::NextSong, true);
    if (std::any_of (w.begin(), w.end(), [] (const std::string& x) { return begins (x, "sfum"); }) || (music && has ({ "togli", "togliamo", "abbassa", "abbassiamo" }))) return done (VoiceCommand::Action::FadeOut);
    if (music && has ({ "torna", "rimetti", "rimettiamo", "riporta", "rientra", "alza", "torni" })) return done (VoiceCommand::Action::FadeIn);
    if (has ({ "ferma", "fermiamo", "fermati", "stop", "fermare" })) return done (VoiceCommand::Action::Stop, true);

    // the part: not the one after "dopo il..." ("dopo il coro andiamo al bridge")
    int part = -1, number = 0, found = 0;
    for (size_t i = 0; i < w.size();)
    {
        size_t used = 0;
        const int p = partAt (w, i, used);
        if (p < 0) { ++i; continue; }
        size_t back = i;
        int n = 0;
        while (back > 0 && i - back < 2 && (numberOf (w[back - 1]) > 0 || any (w[back - 1], { "il", "la", "lo", "l", "al", "alla", "allo", "all", "del", "della", "sul", "sulla", "sullo", "sull", "dal", "dalla", "dallo", "dall", "col" })))
        {
            --back;
            if (n == 0) n = numberOf (w[back]);
        }
        const bool reference = back > 0 && any (w[back - 1], { "dopo", "finito", "finita", "finisce", "questo", "questa" }) && w.size() > i + used + 1;
        if (n == 0 && i + used < w.size()) n = numberOf (w[i + used]) ;
        if (! reference)
        {
            if (part != p || number != n) ++found;
            part = p;
            number = n;
        }
        i += used;
    }
    if (found > 1) return r; // two parts: which one?
    if (part >= 0)
    {
        if (! go && w.size() > 4) return r; // "regia, che bello quel coro stasera"
        r.command.part = part;
        r.command.number = number;
        r.again = again;
        return done (VoiceCommand::Action::GoToPart);
    }
    if (again && w.size() <= 7) return done (VoiceCommand::Action::Repeat);
    if (has ({ "parti", "partiamo", "partire", "partenza" })) return done (VoiceCommand::Action::Play, true);
    return r;
}

VoiceIntent parseWithoutName (const std::string& text)
{
    auto i = parseVoiceIntent ("ascolto, " + text, "ascolto");
    if (i.words < 3) i.understood = false; // "coro", "ripeti": too little without a name
    return i;
}

std::string describe (const VoiceIntent& i)
{
    if (! i.understood) return i.named ? "Non capito" : "";
    using A = VoiceCommand::Action;
    switch (i.command.action)
    {
        case A::GoToPart: return std::string (partInfo (i.command.part).name) + (i.command.number > 0 ? " " + std::to_string (i.command.number) : "") + (i.again ? ", ancora" : "");
        case A::Repeat:   return "Ripeti la parte";
        case A::NextSong: return "Prossima canzone";
        case A::Stop:     return "Ferma";
        case A::FadeOut:  return "Sfuma la musica";
        case A::FadeIn:   return "Torna la musica";
        case A::Play:     return "Parti";
    }
    return "";
}

// ---------------------------------------------------------------------------------------------

SpeechSegmenter::SpeechSegmenter (double sampleRate) : rate (sampleRate), frame (std::max (1, (int) (sampleRate * 0.02))) {}

bool SpeechSegmenter::process (const float* x, int n)
{
    ended = false;
    for (int i = 0; i < n; ++i)
    {
        buffer.push_back (x[i]);
        sum += (double) x[i] * x[i];
        if (++inFrame == frame)
        {
            endOfFrame (10.0 * std::log10 (sum / frame + 1.0e-10));
            inFrame = 0;
            sum = 0.0;
        }
    }
    return ended;
}

void SpeechSegmenter::endOfFrame (double db)
{
    if (! started) { room = std::max (-70.0, db); started = true; }
    // the room: down quickly, up slowly (a band that starts becomes the room in some seconds)
    room += db < room ? (db - room) * 0.2 : std::min (db - room, inside ? 0.02 : 0.08);
    const bool voice = db > room + 8.0 && db > -52.0;
    loud = voice ? loud + 1 : 0;
    quiet = voice ? 0 : quiet + 1;

    if (! inside)
    {
        if (loud >= 4) { inside = true; length = 0; }
        else if (const auto keep = (size_t) (0.4 * rate); buffer.size() > keep + (size_t) rate) // what comes just before a sentence
            buffer.erase (buffer.begin(), buffer.end() - (long) keep);
        if (! inside) return;
        if (const auto keep = (size_t) (0.4 * rate); buffer.size() > keep) buffer.erase (buffer.begin(), buffer.end() - (long) keep);
    }
    ++length;
    const bool pause = quiet >= 30, tooLong = length >= 400; // 0.6 s of silence, 8 s at most
    if (! pause && ! tooLong) return;
    if (length - quiet >= 15 || tooLong) { done = buffer; ended = true; }
    inside = false;
    loud = 0;
    if (tooLong) buffer.erase (buffer.begin(), buffer.end() - (long) std::min (buffer.size(), (size_t) (1.5 * rate))); // the name may be across the cut
    else buffer.clear();
}

std::vector<float> SpeechSegmenter::sentence() { return std::move (done); }
} // namespace pbc
