#pragma once
#include "VoiceCommands.h"
#include <memory>
#include <string>
#include <vector>

// Whisper asked "which of these commands is it?" instead of "what did he say?" (see core/VoiceCommands.h).
// Everything on this computer. Slow calls: use it from one background thread.
class VoiceRecognizer
{
public:
    struct Answer
    {
        int command = -1;        // in the vocabulary; -1 = not sure, do nothing
        int nearest = -1;        // the best one also when it was not good enough
        double below = 0.0;      // how much worse than the free transcription
        double margin = 0.0;     // how much better than the second command
        std::string heard;       // the free transcription
    };

    VoiceRecognizer();
    ~VoiceRecognizer();
    bool load (const std::string& modelFile); // false: not there, not a model, or built without whisper
    bool loaded() const;
    Answer recognise (const std::vector<float>& mono16k, const std::vector<pbc::VoiceCommand>& vocabulary, int threads);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
