#include "Jump.h"
#include <algorithm>

namespace pbc
{
JumpPlan planJump (const Song& song, int targetSection, int64_t nowSample,
                   double sampleRate, int64_t minLeadSamples)
{
    JumpPlan plan;
    if (targetSection < 0 || static_cast<size_t> (targetSection) >= song.sections.size() || sampleRate <= 0.0)
        return plan;

    plan.targetSection = targetSection;
    plan.targetStartSample = song.sectionStartSample (targetSection, sampleRate);
    plan.boundarySample = song.tempo.nextBarBoundarySample (nowSample, sampleRate, minLeadSamples);
    plan.valid = true;
    return plan;
}
std::vector<PlayBlock> buildPlayBlocks (const Song& song, double sampleRate)
{
    std::vector<PlayBlock> out;
    for (int i : song.playOrder())
    {
        const auto& s = song.sections[(size_t) i];
        out.push_back ({ i, song.tempo.barToSample (s.startBar, sampleRate), song.tempo.barToSample (s.endBar(), sampleRate) });
    }
    return out;
}

double arrangedRemainingSeconds (const std::vector<PlayBlock>& blocks, int cursor, int64_t now, double sampleRate)
{
    if (cursor < 0 || (size_t) cursor >= blocks.size() || sampleRate <= 0.0)
        return 0.0;
    int64_t left = std::max<int64_t> (0, blocks[(size_t) cursor].end - now);
    for (size_t k = (size_t) cursor + 1; k < blocks.size(); ++k)
        left += blocks[k].end - blocks[k].start;
    return (double) left / sampleRate;
}
} // namespace pbc
