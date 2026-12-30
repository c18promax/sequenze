#pragma once
#include <array>
#include "AudioEngine.h"
#include "Ui.h"
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

// Row of numbered block chips in playing order (click = jump) with a status card on the left
// and the arrangement on the right. The blocks can be edited: drag to reorder, right-click to
// duplicate / remove / insert, "+" to add. Editing "Originale" makes a new arrangement first.
class SectionBar : public juce::Component
{
public:
    explicit SectionBar (AudioEngine& e);

    std::function<void (int)> onBlockClicked;      // index in the playing order
    std::function<void()> onArrangementEdited;      // for undo / save / repaint

    static void addLengthMenu (juce::PopupMenu& m, int baseId, int current); // 1..32 bars + "Altro..."
    void songChanged() { scrollX = 0; lastKey = {}; hoverChip = -1; resized(); repaint(); }
    bool tick(); // called with the screen's refresh; true if something has to be drawn again

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMove (const juce::MouseEvent& e) override { setHover (chipIndexAt (e.x)); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }

    juce::Rectangle<int> blocksArea() const { return juce::Rectangle<int>::leftTopRightBottom (cardW + 12, 0, chipsRight(), getHeight()); }
    juce::Rectangle<int> blockBounds (int i) const { return juce::Rectangle<float> (chipX (i), 0.0f, (float) chipW, (float) getHeight()).toNearestInt().reduced (0, ui::board() ? 8 : 4); }

    void setEditMode (bool on) { editMode = on; clampScroll(); repaint(); } // off: the blocks are only played

    static constexpr int preferredHeight = 62;

private:
    // sizes grow with the bar's height (timeline hidden: big blocks to tap live)
    int cardW = 210;
    int chipW = 128;
    float k = 1.0f;
    int gap = 6;
    int arrW = 150; // the arrangement on the right; the part on the left takes the same room

    int chipIndexAt (int x) const;      // -1 none, numBlocks = the "+" chip
    float chipX (int i) const { return (float) (cardW + 12) + (float) i * (float) (chipW + gap) - scrollX; }
    int chipsRight() const { return getWidth() - arrW - 8; }
    void clampScroll();
    void paintBoard (juce::Graphics&);
    juce::String cardTitle() const, cardMain() const, cardSub() const;
    juce::String blockName (int blockIndex) const;
    juce::Rectangle<float> loopIconBounds (int blockIndex) const;
    static void drawLoopIcon (juce::Graphics&, juce::Rectangle<float>, bool on);
    static bool blinkOn();

    void showArrangementMenu();
    void showBlockMenu (int blockIndex);
    void addSectionMenu (juce::PopupMenu& m, int baseId) const;
    // empty songs: a new part of any type (8 bars, added at the end of the song) can be put anywhere
    void addNewPartMenu (juce::PopupMenu& m, int baseId) const;
    int appendNewSection (int part); // returns its id
    // empty songs: parts back to back
    void structureEdited();
    void askLength (int sectionIndex);
    // edits on the active arrangement (makes one from "Originale" if needed)
    void editBlocks (std::function<int (std::vector<int>& ids)> edit); // returns the cursor shift
    void askArrangementName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done);

    AudioEngine& engine;
    ui::IconButton arrangementButton { ui::IconButton::Icon::None, "Originale" };
    float scrollX = 0.0f;
    juce::String lastKey, lastCard;
    int lastProgressPx = -2;
    float blockProgress (int blockIndex) const; // 0..1 inside the block, -1 none
    std::array<juce::Rectangle<float>, 3> textRows (juce::Rectangle<float> box) const;
    int lastCurrent = -2;
    int hoverChip = -1;                 // its repeat symbol shows
    void setHover (int i);
    juce::Rectangle<int> chipArea (int i) const;
    juce::uint32 lastTextMs = 0;
    int dragFrom = -1, dropAt = -1;
    bool dragging = false, editMode = false;
};
