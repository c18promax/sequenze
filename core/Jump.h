#pragma once
#include "Song.h"
#include <cstdint>
#include <vector>

namespace pbc
{
struct JumpPlan
{
    bool valid = false;
    int targetSection = -1;
    int64_t boundarySample = 0;    // where (in the current playback) the jump happens: a bar line
    int64_t targetStartSample = 0; // where playback continues: start of the target section
};

// One block of the playing order, in samples of the file.
struct PlayBlock
{
    int section = -1;
    int64_t start = 0, end = 0;
};
std::vector<PlayBlock> buildPlayBlocks (const Song& song, double sampleRate);

// Seconds left until the end of the arrangement, playing block `cursor` at `nowSample`.
double arrangedRemainingSeconds (const std::vector<PlayBlock>& blocks, int cursor, int64_t nowSample, double sampleRate);

// Pure function: the engine feeds it the current position and a minimum lead time.
JumpPlan planJump (const Song& song, int targetSection, int64_t nowSample,
                   double sampleRate, int64_t minLeadSamples);
} // namespace pbc
