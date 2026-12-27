#include "Keys.h"
#include "Loudness.h"
#include "Pad.h"
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace pbc
{
std::string transposedCode (int semitones) { return "t" + std::string (semitones > 0 ? "+" : "") + std::to_string (semitones); }

std::string keyCode (const Song& s, int version)
{
    if (version < 0 || (size_t) version >= s.versions.size()) return "o";
    const auto& v = s.versions[(size_t) version];
    return v.generated ? transposedCode (v.semitones) : "f:" + v.key;
}

int versionForCode (const Song& s, const std::string& code)
{
    if (code == "o") return -1;
    for (size_t i = 0; i < s.versions.size(); ++i)
        if (keyCode (s, (int) i) == code) return (int) i;
    return -2;
}

std::string keyNameForCode (const Song& s, const std::string& code)
{
    if (const int v = versionForCode (s, code); v >= 0) return s.versions[(size_t) v].key;
    if (code.size() > 1 && code[0] == 't')
    {
        const int st = std::atoi (code.c_str() + 1);
        return s.key.empty() ? code.substr (1) : transposeKeyName (s.key, st);
    }
    return code.compare (0, 2, "f:") == 0 ? code.substr (2) : s.key;
}

int versionInKey (const Song& s, const std::string& key)
{
    bool minor = false;
    const int pc = keyPitchClass (key, minor);
    auto same = [&] (const std::string& k) { bool m = false; const int p = keyPitchClass (k, m); return pc >= 0 ? p == pc && m == minor : ! k.empty() && k == key; };
    if (same (s.key)) return -1;
    for (size_t i = 0; i < s.versions.size(); ++i)
        if (same (s.versions[i].key)) return (int) i;
    return -2;
}

bool sameTitle (const std::string& a, const std::string& b)
{
    auto plain = [] (const std::string& t)
    {
        std::string r;
        for (char c : t)
            if ((unsigned char) c >= 128 || std::isalnum ((unsigned char) c)) r += (char) ((unsigned char) c < 128 ? std::tolower ((unsigned char) c) : c);
        return r;
    };
    const auto x = plain (a);
    return ! x.empty() && x == plain (b);
}

Merged mergeKeys (Song& keep, const Song& other)
{
    Merged r;
    if (keep.isEmpty() || other.isEmpty()) { r.problem = MergeProblem::Empty; return r; }
    // one grid and one set of parts for every key: the recordings have to run together
    if (keep.lengthSeconds > 0.0 && other.lengthSeconds > 0.0 && std::abs (keep.lengthSeconds - other.lengthSeconds) > 0.5)
    {
        r.problem = MergeProblem::Length;
        return r;
    }
    const bool sameFiles = keep.tracks[0].file == other.tracks[0].file;
    if (! sameFiles && (keep.key.empty() || other.key.empty())) { r.problem = MergeProblem::Key; return r; }

    std::vector<std::string> mine, theirs;
    for (const auto& t : keep.tracks) mine.push_back (t.name);
    for (const auto& t : other.tracks) theirs.push_back (t.name);
    const auto match = matchFilesToTracks (mine, theirs);

    const bool sameKey = sameFiles || versionInKey (keep, other.key) == -1;
    int semitones = 0; // from keep's key to other's
    if (! sameKey)
    {
        bool a = false, b = false;
        const int x = keyPitchClass (keep.key, a), y = keyPitchClass (other.key, b);
        if (x >= 0 && y >= 0) semitones = ((y - x) % 12 + 12 + 6) % 12 - 6;
    }

    auto files = [&] (const KeyVersion* v) // in the order of keep's tracks
    {
        std::vector<std::string> f;
        for (size_t i = 0; i < keep.tracks.size(); ++i)
        {
            std::string path;
            if (const int j = match[i]; j >= 0)
            {
                if (v != nullptr && (size_t) j < v->files.size()) path = v->files[(size_t) j];
                if (path.empty() && ! sameKey) path = other.tracks[(size_t) j].file; // their own click, guide and drums
            }
            f.push_back (path);
        }
        return f;
    };

    r.map.assign (other.versions.size() + 1, -1);
    if (! sameKey)
    {
        int at = versionInKey (keep, other.key);
        if (at == -2)
        {
            KeyVersion v;
            v.key = other.key;
            v.files = files (nullptr);
            keep.versions.push_back (v);
            at = (int) keep.versions.size() - 1;
            ++r.added;
        }
        r.map[0] = at;
    }
    for (size_t i = 0; i < other.versions.size(); ++i)
    {
        const auto& o = other.versions[i];
        int at = versionInKey (keep, o.key);
        if (at == -2)
        {
            auto v = o;
            v.files = files (&o);
            if (v.generated)
            {
                v.semitones += semitones;
                if (v.semitones > 6) v.semitones -= 12;
                if (v.semitones < -6) v.semitones += 12;
            }
            keep.versions.push_back (v);
            at = (int) keep.versions.size() - 1;
            ++r.added;
        }
        r.map[i + 1] = at;
    }
    if (keep.artist.empty()) keep.artist = other.artist;
    if (keep.album.empty()) keep.album = other.album;
    if (keep.cover.empty()) keep.cover = other.cover;
    return r;
}
}
