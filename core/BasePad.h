#pragma once
#include <vector>

namespace pbc
{
// The pad that comes with the app: root and fifth on four octaves (no third: it goes with every chord of the key),
// made by calculation, so it belongs to nobody else. A loop of about 44 s with no seam at all: it is one period of a
// spectrum. pitchClass 0-11 (C = 0). Takes a few tenths of a second.
bool renderBasePad (int pitchClass, double sampleRate, std::vector<float>& left, std::vector<float>& right);
} // namespace pbc
