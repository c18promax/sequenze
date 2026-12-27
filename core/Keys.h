#pragma once
#include "Song.h"
#include <string>
#include <vector>

// The keys of a song: one song in the library, its keys inside.
namespace pbc
{
// A key written so that it can be kept in a setlist and found again after the versions changed:
// "o" the original, "t+5" transposed by the app, "f:E" files recorded in that key.
std::string keyCode (const Song& s, int version);
std::string transposedCode (int semitones);
int versionForCode (const Song& s, const std::string& code); // -1 the original, -2 not there (or to be prepared again)
std::string keyNameForCode (const Song& s, const std::string& code);

// The version in this key (same note, same mode): -1 the original, -2 none
int versionInKey (const Song& s, const std::string& key);

bool sameTitle (const std::string& a, const std::string& b); // capitals, spaces and signs aside

enum class MergeProblem { None, Empty, Length, Key };
struct Merged
{
    MergeProblem problem = MergeProblem::None;
    std::vector<int> map;  // map[v + 1]: where the version v of the other song is now
    int added = 0;         // new keys
};
// The keys of `other` (its own files and its versions) go into `keep`, which keeps its parts and mixer.
Merged mergeKeys (Song& keep, const Song& other);
}
