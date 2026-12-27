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
void setIcon (juce::Component& w, const juce::Image& i) { if (auto* p = w.getPeer()) p->setIcon (i); }
float notchHeight (juce::Component&) { return 0.0f; }
}
