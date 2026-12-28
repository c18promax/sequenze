#pragma once
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

// The whole screen, the strip beside the MacBook's notch included. macOS' own full screen leaves that strip black,
// so on the Mac the window loses its frame and covers the screen by itself; the menu bar comes back when the
// pointer touches the top. Elsewhere it is the system's full screen.
namespace fullscreen
{
void attach (juce::Component& window, std::function<void()> onGreenButton); // the green button does this instead
bool isFilled (juce::Component& window);         // as big as it can be with the menu bar and the Dock in sight
void fill (juce::Component& window, bool on);   // off: the size it had before
bool cover (juce::Component& window, bool on);  // true if the screen is now covered
void refit (juce::Component& window);           // another zoom or another screen while it is covered
void setIcon (juce::Component& window, const juce::Image& icon); // in the Dock (while the app is open), in the taskbar
juce::String menuText();                         // the menu bar as macOS has it (for the trial runs)
float notchHeight (juce::Component& window);    // in points: how much of the top the notch takes (0: no notch)
}
