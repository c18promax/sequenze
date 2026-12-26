#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

// The Mac's own speech recognition, in Italian, only if it can work on this Mac (no internet, nothing sent out).
class AppleSpeech
{
public:
    AppleSpeech();
    ~AppleSpeech();
    static bool compiledIn();
    void askPermission (std::function<void()> done); // done: on any thread
    std::string problem() const;                     // empty: ready
    // Waits for the answer: from a background thread.
    std::string transcribe (const std::vector<float>& mono16k, const std::vector<std::string>& expected);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
