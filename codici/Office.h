#pragma once
#include "Access.h"
#include <vector>

// Who has a code. Everything stays on Matteo's computer: the key that signs the codes, the one of Backblaze, the list.
struct Person
{
    juce::String id, name, keyId, text; // text: the code to give them
    juce::String folder;                // of theirs, always the same
    int made = 0, days = 0, lastDay = 0;
    double gigabytes = 2.0;
    bool blocked = false;
};

class Office
{
public:
    static constexpr int daysToStart = 30, daysAfter = 30; // to put the code in; to take the songs back once it is over
    explicit Office (juce::File store, juce::String server = "https://api.backblazeb2.com");
    bool linked() const { return bucketId.isNotEmpty(); }
    juce::String publicKey() const { return pub.toBase64Encoding(); }
    const std::vector<Person>& people() const { return all; }
    // all these wait for Backblaze; "" or what went wrong
    juce::String link (const juce::String& keyId, const juce::String& key);
    juce::String add (const juce::String& name, int days, double gigabytes);
    juce::String renew (const juce::String& id, int days); // a new code, the same folder
    juce::String block (const juce::String& id);

private:
    struct Answer { int status = 0; juce::var body; };
    juce::String authorize();
    juce::String ask (const juce::String& what, const juce::var& with, juce::var& body);
    juce::String give (Person&, int days);
    juce::String takeKey (Person&);
    Person* find (const juce::String& id);
    bool save() const;
    juce::File file;
    juce::MemoryBlock secret, pub;
    juce::String server, masterId, masterKey, bucketId, account, api, token;
    std::vector<Person> all;
};
