#pragma once
#include <juce_core/juce_core.h>

// The personal code: who, for how long, and the key of that person's space in the cloud. It is signed, so it can be
// read without internet and nobody can write one. Looked at only when the app opens, never while it plays.
namespace permit
{
struct Code
{
    juce::String id, name;       // id: which code it is
    int days = 0;                // from the day it is put in
    int startBy = 0, lastDay = 0; // days since 1970: to be put in by; never valid after
    juce::String keyId, key;     // the space in the cloud (empty: none)
    double gigabytes = 0.0;
    bool cloud() const { return keyId.isNotEmpty() && key.isNotEmpty(); }
};

juce::String write (const Code&, const juce::MemoryBlock& secret);                       // the one who gives them
std::optional<Code> read (const juce::String& text, const juce::MemoryBlock& publicKey); // nothing: not one of ours
void newKeys (juce::MemoryBlock& secret, juce::MemoryBlock& publicKey);
int today();

class Pass // the code in use on this computer
{
public:
    enum State { None, Valid, Expired, Blocked };
    Pass (juce::File store, juce::MemoryBlock publicKey);
    void load (int day);                              // when the app opens
    juce::String enter (const juce::String& text, int day); // "" if it is good, or what is wrong with it
    void setBlocked (bool);                           // the cloud said so: from the next opening (given back: at once)
    State state() const { return now; }
    bool canPlay() const { return now == Valid; }
    int daysLeft() const { return juce::jmax (0, end - day + 1); } // today included
    int lastDay() const { return end; }
    const Code& code() const { return current; }

private:
    void save() const;
    void work();
    juce::File file;
    juce::MemoryBlock key;
    juce::String text;
    Code current;
    State now = None;
    int started = 0, day = 0, end = 0;
    bool blocked = false;
};
} // namespace permit
