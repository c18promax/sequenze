#pragma once
#include <juce_core/juce_core.h>
#include <functional>
#include <vector>

// The personal space on Backblaze B2, by its own interface (version 3). Every call waits for the answer: never from
// the window, never from the audio. The key given sees one folder only.
namespace cloud
{
struct Item { juce::String name, id; juce::int64 size = 0; }; // name: inside the personal folder
using Progress = std::function<bool (juce::int64 done)>;      // false: stop

class Space
{
public:
    enum Result { Ok, NoInternet, Refused /* the key was taken away or has expired */, Full, Stopped, Failed };
    Space (juce::String keyId, juce::String key, juce::int64 roomBytes, juce::String server = "https://api.backblazeb2.com");
    Result connect();
    Result list (std::vector<Item>&, const juce::String& under = {});
    Result upload (const juce::File&, const juce::String& name, const Progress& = {});
    Result download (const Item&, const juce::File& to, const Progress& = {}); // whole or not at all
    Result remove (const Item&);
    juce::int64 used() const { return usedBytes; } // as of the last list of everything
    juce::int64 room() const { return roomBytes; }
    static juce::String text (Result);

private:
    struct Answer { int status = 0; juce::var body; };
    Answer ask (const juce::String& what, const juce::var& with);  // with a new permission if the old one ran out
    Result resultOf (const Answer&) const;
    juce::String keyId, key, server, api, files, token, bucketId, bucketName, prefix;
    juce::int64 roomBytes, usedBytes = 0;
};

juce::String sha1 (const void* data, size_t bytes); // what Backblaze checks an upload with
} // namespace cloud
