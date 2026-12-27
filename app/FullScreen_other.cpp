#include "FullScreen.h"

namespace fullscreen
{
void attach (juce::Component&, std::function<void()>) {}
bool cover (juce::Component& w, bool on)
{
    auto& d = juce::Desktop::getInstance();
    d.setKioskModeComponent (on ? &w : nullptr, false);
    return d.getKioskModeComponent() == &w;
}
void refit (juce::Component&) {}
float notchHeight (juce::Component&) { return 0.0f; }
}
