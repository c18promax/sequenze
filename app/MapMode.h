#pragma once
#include "Ui.h"

class MainComponent;

// Key / MIDI on: everything that can be given a key or a MIDI control is lit, a click picks it.
class MapOverlay : public juce::Component
{
public:
    explicit MapOverlay (MainComponent& o) : owner (o) { setWantsKeyboardFocus (false); }
    void refresh();                 // at every tick: the tracks scroll, the song changes
    bool hitTest (int x, int y) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void paint (juce::Graphics&) override;

private:
    juce::String at (juce::Point<int>) const;
    MainComponent& owner;
    juce::String shown;
};

// In place of the setlist meanwhile: the commands without a button, and the list of what is given.
class MapPanel : public juce::Component
{
public:
    explicit MapPanel (MainComponent& o);
    static constexpr int extras = 6;
    static const char* extraId (int i);
    static const char* extraName (int i);
    juce::Rectangle<int> extraArea (int i) const;
    void refresh();
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    static constexpr int rowH = 46;
    juce::Rectangle<int> listArea() const;
    juce::Rectangle<int> row (int i) const;
    std::vector<int> rows() const;  // indexes in the map
    MainComponent& owner;
    ui::IconButton surface;
    float scroll = 0.0f;
    int dragRow = -1;               // the range of a fader, dragged up and down
    bool dragHi = false;
    float dragFrom = 0.0f;
    juce::String shown;
};
