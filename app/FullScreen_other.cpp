#include "FullScreen.h"

namespace fullscreen
{
void attach (juce::Component&, std::function<void()>) {}
bool isFilled (juce::Component& w) { auto* d = dynamic_cast<juce::DocumentWindow*> (&w); return d != nullptr && d->isFullScreen(); }
void fill (juce::Component& w, bool on) { if (auto* d = dynamic_cast<juce::DocumentWindow*> (&w)) d->setFullScreen (on); }
juce::String menuText() { return {}; }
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
