#pragma once
#include "VoiceCommands.h"
#include <string>
#include <vector>

namespace pbc
{
// A free sentence that begins with a name: "ok regia, andiamo al coro", "regia, rifacciamo la seconda strofa".
// Without the name nothing is a command. After it, the sense counts and not the exact words.
struct VoiceIntent
{
    bool named = false;     // the name was said
    int words = 0;          // how many follow it (the name itself not counted)
    bool understood = false;
    VoiceCommand command;   // action, part, number (no phrases)
    bool again = false;     // "rifacciamo", "ancora": the same part once more
    bool risky = false;     // stop, next song: to be confirmed
};
VoiceIntent parseVoiceIntent (const std::string& text, const std::string& name);
// The same sentence without the name: only with a verb that asks for a part ("rifacciamo il coro").
VoiceIntent parseWithoutName (const std::string& text);
std::string describe (const VoiceIntent&); // for the screen: "Coro", "Seconda strofa", "Ripeti"...

// Cuts a microphone that is always open into sentences: only when somebody speaks louder than the room.
class SpeechSegmenter
{
public:
    explicit SpeechSegmenter (double sampleRate);
    // true when a sentence has just ended: take it with sentence()
    bool process (const float* x, int n);
    std::vector<float> sentence();
    bool speaking() const { return inside; }
    double roomDb() const { return room; }

private:
    void endOfFrame (double db);
    double rate;
    int frame, inFrame = 0;
    double sum = 0.0, room = -60.0;
    bool inside = false, ended = false, started = false;
    int loud = 0, quiet = 0, length = 0;
    std::vector<float> buffer; // the sentence, with a little before it
    std::vector<float> done;
};
} // namespace pbc
