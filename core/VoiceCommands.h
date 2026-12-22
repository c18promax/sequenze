#pragma once
#include <string>
#include <vector>
#include "Jump.h"
#include "Song.h"

namespace pbc
{
// Voice commands for the sequence ("vai al coro", "ripeti la parte", "sfuma la musica").
//
// Not dictation: the recogniser is never asked "what did he say?" but "which of these phrases is the closest,
// and is it close enough?". The list holds only what makes sense in the song that is loaded, so a bridge is
// never understood in a song without one. In our tests free transcription of single words ("coro") is wrong most
// of the time with a small model; whole phrases chosen from a list are right (see docs/comandi-vocali.md).
struct VoiceCommand
{
    enum class Action { GoToPart, Repeat, NextSong, Stop, FadeOut, FadeIn, Play };
    Action action = Action::GoToPart;
    int part = -1;                    // GoToPart: pbc::Part
    int number = 0;                   // "la seconda strofa" = 2; 0 = the next one that comes
    std::vector<std::string> phrases; // the ways to say it, the first one is shown on screen
};

// The phrases for this song: its parts (a numbered one if there are several), and the fixed ones.
std::vector<VoiceCommand> voiceVocabulary (const Song& song);

// How sure we must be. Scores are log-likelihoods of each command given the audio (0 = certain), `anything` is
// the score of the free transcription: a sentence that is not a command scores far better there.
struct VoiceThresholds
{
    double maxBelowFree = 6.0;  // how much worse than the free transcription the best command may be
    double minMargin = 1.5;     // how much better than the second best command
};
int chooseVoiceCommand (const std::vector<double>& scores, double anything, const VoiceThresholds& = {}); // -1 = not sure: do nothing

// A transcript (from any recogniser) against the vocabulary, small mistakes allowed. -1 = none, or more than one.
int matchVoiceText (const std::vector<VoiceCommand>& vocabulary, const std::string& text);

// Which block of the arrangement "vai al coro" means now: the next one after the current block, else the last
// one before it (the leader wants to go back). -1 = there is none.
int resolveVoiceBlock (const Song& song, const std::vector<PlayBlock>& blocks, int currentBlock, const VoiceCommand& command);
} // namespace pbc
