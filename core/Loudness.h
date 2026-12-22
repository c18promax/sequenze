#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace pbc
{
// Integrated loudness (ITU-R BS.1770-4 / EBU R128: K-weighting, 400 ms blocks, absolute -70 LUFS
// and relative -10 LU gates) and true peak (4x oversampling). Feed it the whole file block by block.
class LoudnessMeter
{
public:
    LoudnessMeter (double sampleRate, int numChannels);

    void process (const float* const* channels, int numSamples);

    double integratedLufs() const;   // -100 if (almost) silent
    double truePeakDb() const;       // dBTP

private:
    struct Biquad { double b0, b1, b2, a1, a2; };
    struct ChannelState { double z1a = 0, z2a = 0, z1b = 0, z2b = 0; std::vector<float> line; }; // line: 11 past samples + a chunk

    double sr;
    int numCh;
    Biquad shelf {}, highpass {};
    std::vector<ChannelState> state;
    int subBlockLen = 4800;            // 100 ms
    int subCount = 0;
    double subEnergy = 0.0;            // weighted sum of channel energies inside the current sub-block
    std::vector<double> subBlocks;     // mean square of each 100 ms sub-block (all channels summed)
    float peak = 0.0f;
    std::vector<float> tpTable;        // 4 phases x 12 taps
    float tpMaxGain = 1.0f;            // no interpolated value can exceed the samples around it by more than this
    static constexpr int chunk = 64;
};

// Gain that brings a measured stem to the target, without letting its true peak exceed the ceiling.
// Returns 0 for silent / unknown measurements.
float levellerGainDb (double measuredLufs, double truePeakDb, double targetLufs, double ceilingDbtp);

// ---- track roles ---------------------------------------------------------------------------------
enum class TrackRole { Music = 0, Click = 1, Guide = 2, Drums = 3, Vocals = 4 };

TrackRole guessTrackRole (const std::string& stemName);
const char* trackRoleName (TrackRole);
bool roleIsLevelled (TrackRole r);     // click and guide get the LUFS leveller
bool roleIsTransposed (TrackRole r);   // click, guide, drums stay as they are

// ---- keys ----------------------------------------------------------------------------------------
// "D" +2 -> "E", "F#m" -1 -> "Fm", "Bb" +1 -> "B". Unknown keys keep their text plus the offset.
std::string transposeKeyName (const std::string& key, int semitones);

// Matches files recorded in another key to the song's tracks by name ("Bass - D.wav" -> "Bass - Eb.wav").
// Result: for each track, the index of its file or -1.
std::vector<int> matchFilesToTracks (const std::vector<std::string>& trackNames,
                                     const std::vector<std::string>& fileNames);
std::string normalisedStemName (const std::string& name);
} // namespace pbc
