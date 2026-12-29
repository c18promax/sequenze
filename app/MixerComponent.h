#pragma once
#include "AudioEngine.h"
#include "Ui.h"
#include <juce_gui_basics/juce_gui_basics.h>

// One channel strip: dB readout, fader + meter, M / S, output selector, name.
class MixerStrip : public juce::Component
{
public:
    struct Config
    {
        juce::String name;
        juce::String sub;                 // small second line under the name (e.g. "Mono")
        bool hasMute = true, hasSolo = true, hasOutput = true;
        juce::StringArray outputs;
        int outputIndex = 0;
        juce::Colour accent = ui::col::accent;
        bool master = false;
        float initialDb = 0.0f;
        bool hasMoreButton = false;       // "..." under the name (options menu)
        bool outputRow = false;           // board: leaves the row of the outputs empty (Master), so that M lines up
        bool lineBefore = false;          // a line on the left: the app's own strips start here
    };

    explicit MixerStrip (const Config& c);

    std::function<void (float)> onGain;
    std::function<void (bool)> onMute, onSolo;
    std::function<void (int)> onOutput;
    std::function<void (juce::Component&)> onMore;

    bool setMeter (float linearPeak) { return meter.setLevel (linearPeak); }
    bool moving() const { return meter.moving(); }
    void setMuted (bool m) { muteButton.setOn (m); }
    void setSolo (bool on) { soloButton.setOn (on); }
    void setSub (const juce::String& text, juce::Colour colour)
    {
        if (text == cfg.sub && colour == subColour) return;
        const bool relayout = text.isEmpty() != cfg.sub.isEmpty();
        cfg.sub = text;
        subColour = colour;
        if (relayout) resized();
        repaint();
    }
    std::function<void()> onNameClicked;    // click on the name: role menu
    // drag the name sideways: move the track (x in the parent's coordinates)
    std::function<void (int)> onNameDragged;
    std::function<void (int)> onNameDropped;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    float getDb() const { return fader.getDb(); }
    // commanded from outside (Key / MIDI)
    void moveTo (float db) { fader.setDb (db, true); }
    bool hasMute() const { return cfg.hasMute; }
    bool hasSolo() const { return cfg.hasSolo; }
    const juce::String& name() const { return cfg.name; }
    ui::Fader& faderPart() { return fader; }
    ui::IconButton& mutePart() { return muteButton; }
    ui::IconButton& soloPart() { return soloButton; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void paintBoard (juce::Graphics&);
    void layoutBoard();

    static inline int& stripWidth = ui::metrics.stripW;
    static inline int& nameRowsH = ui::metrics.nameRowsH; // name + second line, same in every strip
    bool nameDown = false, nameDragging = false;

private:
    Config cfg;
    ui::Fader fader;
    ui::LevelMeter meter;
    ui::IconButton muteButton { ui::IconButton::Icon::None, "M" }, soloButton { ui::IconButton::Icon::None, "S" };
    juce::ComboBox outputBox;
    juce::String dbString;
    juce::Colour subColour = ui::col::textDim;
    std::unique_ptr<ui::IconButton> moreButton;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerStrip)
};

// Live mixer: one strip per active stem (scrolls horizontally if needed) plus Click, Pad and Master.
class MixerComponent : public juce::Component
{
public:
    explicit MixerComponent (AudioEngine& e);

    void rebuild();   // after a song is loaded
    void refreshLabels(); // role / leveller line under each stem name
    std::function<void (int)> onGuideChannel; // saved in the app settings
    std::function<void (int)> onClickChannel, onPadOutput; // the same: outputs of the app's own strips
    std::function<void (float)> onMasterLevel;
    void setMasterDb (float db) { masterDb = db; }
    std::function<void (juce::Component&)> onClickOptions; // "..." on the click strip
    std::function<void (int)> onRemoveTrack;   // take a track out of the song
    std::function<void()> onGuideChoiceChanged;
    std::function<void (int, int)> onMoveTrack; // from, to (final index)
    std::function<void (int)> onRenameTrack;
    bool tick();      // ~30 Hz: meters; true if one has moved
    bool moving() const; // a meter is still falling
    void resized() override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void paint (juce::Graphics&) override;

    // every strip with its name for the Key / MIDI map: the tracks by their place ("t1"), the app's own by name
    struct StripRef { juce::String id, name; MixerStrip* strip; juce::Rectangle<int> within; };
    std::vector<StripRef> strips() const
    {
        std::vector<StripRef> r;
        const auto view = viewport.getBounds();
        for (int i = 0; i < stemStrips.size(); ++i) r.push_back ({ "t" + juce::String (i + 1), stemStrips[i]->name(), stemStrips[i], view });
        for (int i = 0; i < loopStrips.size(); ++i) r.push_back ({ "l" + juce::String (i + 1), loopStrips[i]->name(), loopStrips[i], view });
        for (const auto& [id, s] : { std::pair<const char*, MixerStrip*> { "click", clickStrip.get() }, { "guide", guideStrip.get() }, { "pad", padStrip.get() }, { "master", masterStrip.get() } })
            if (s != nullptr) r.push_back ({ id, s->name(), s, getLocalBounds() });
        return r;
    }

    static constexpr int preferredHeight = 262;

private:
    class Container : public juce::Component {};
    class Marker : public juce::Component { public: void paint (juce::Graphics& g) override { g.fillAll (ui::col::accent); } };

    AudioEngine& engine;
    juce::Viewport viewport;
    Container container;
    Marker dropMarker;                    // where a dragged track would go
    int dropIndexFor (int x) const;
    int pitch() const { return pitchNow > 0 ? pitchNow : MixerStrip::stripWidth; } // board: as many tracks as fit
    int pitchNow = 0;
    juce::OwnedArray<MixerStrip> stemStrips, loopStrips;
    std::unique_ptr<MixerStrip> clickStrip, guideStrip, padStrip, masterStrip;
    int shownOutputs = 0;
    float masterDb = 0.0f;
    bool masterMuted = false;
    float clickDb = 0.0f, padDb = 0.0f, guideDb = 0.0f;
    bool guideMuted = false;
    bool clickMuted = false, padMuted = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MixerComponent)
};
