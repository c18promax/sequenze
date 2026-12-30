#pragma once
#include "AudioEngine.h"
#include "Peaks.h"
#include "Ui.h"
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

// Arrangement view: bar ruler, a strip of coloured sections, then one lane per stem with its own
// waveform (name + output on the left), and a playhead. Scrolls and zooms, follows the playhead.
//
//  play mode : click a section = jump to it (quantised to the bar line) / move the playhead when stopped
//  edit mode : drag section boundaries (snap to bars), right-click or double-click a section for
//              split / merge / part name. The grid is locked (the ruler moves the playhead) until the
//              padlock on the ruler is opened: then drag the ruler to slide the audio under the grid
//              (bar 1, snaps to the clicks), shift-drag it to stretch the tempo
class TimelineComponent : public juce::Component
{
public:
    static inline int& headerW = ui::metrics.headerW;
    static inline int& rulerH = ui::metrics.rulerH;
    static int lanesTopFixed() { return ui::metrics.rulerH + ui::metrics.sectionH; } // ruler + arrangement row: the folded timeline
    explicit TimelineComponent (AudioEngine& e);

    void updateStemPeaks (StemPeaks p);
    void setStemPeaks (StemPeaks p);
    void songChanged();              // new song or replaced structure: refit and repaint
    void arrangementChanged();       // blocks added / removed / another arrangement chosen
    void setEditMode (bool on);
    bool isEditMode() const { return editMode; }
    void setFollow (bool on) { follow = on; }
    void zoomBy (double factor, double anchorX = -1.0);
    void zoomToFit();
    void setFolded (bool f) { folded = f; clampView(); } // one row: the whole song, no zoom
    bool tick(); // called with the screen's refresh; true if something has to be drawn again

    std::function<void()> onStructureChanged;
    std::function<void()> onGridChanged;
    std::function<void()> onTap;           // Edit, multitracks: the ONE of a bar, tapped while it plays
    std::function<void()> onAddLoops;      // "+ Loop" (empty songs): the owner opens the file chooser
    std::function<void()> onLoopsChanged;  // a loop lane removed
    std::function<void (int, int)> onMoveTrack; // track names: move (from, to)
    std::function<void (int)> onRemoveTrack;
    std::function<void (int)> onRenameTrack;

    // New part starting at `bar` (a section that already starts there just changes part).
    bool addPartAtBar (int bar, int part);
    void showAddPartMenu (int bar, juce::Component* target);
    void addPartAtPlayhead();
    bool deleteSelectedSection(); // Delete / Backspace in edit mode  // "+ Parte" button and P key (edit mode)   // bar 1 or tempo moved by hand (edit mode, ruler)

    // Click positions found by the analysis: dragging the grid snaps bar 1 to them.
    void setClickOnsets (std::vector<double> seconds) { onsets = std::move (seconds); }
    bool nudgeGrid (double seconds); // false: the grid is locked
    void setGridLocked (bool locked);
    bool isGridLocked() const { return gridLocked; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scaleFactor) override;

private:
    ui::IconButton addPartButton { ui::IconButton::Icon::None, "+ Parte" };
    ui::IconButton tapButton { ui::IconButton::Icon::None, "Tap" };
    ui::IconButton addLoopButton { ui::IconButton::Icon::None, "+ Loop" };
    int numLanes() const; // stems, or loop lanes in an empty song
    void updateLoopButton();
    static inline int& sectionH = ui::metrics.sectionH;

    const pbc::Song& song() const { return engine.getSong(); }
    double sr() const { return engine.getSampleRate(); }
    double barToX (double bar) const { return headerW + (bar - viewStartBar) * pxPerBar; }
    double xToBar (double x) const { return viewStartBar + (x - headerW) / pxPerBar; }
    double visibleBars() const { return (double) (getWidth() - headerW) / pxPerBar; }
    double minBar() const;
    double maxBar() const;
    void clampView();
    int lanesTop() const { return rulerH + sectionH; }
    int laneHeight() const;

    // What the strip and the lanes show: the file's sections, or (an arrangement is playing, not in EDIT)
    // its blocks one after the other, each with its own audio. Bars on screen = "view bars".
    struct Item { int section; int block; double start; int bars; };
    mutable std::vector<Item> items;
    mutable bool arranged = false;
    void refreshItems() const;
    double viewToFileBar (double viewBar) const;
    double playViewBar() const;
    int currentItem() const;
    int pendingItem() const;
    int itemAtBar (double viewBar) const;

    int sectionAtBar (double bar) const;
    int boundaryNear (int x) const;
    void locateToBar (double bar);
    void showEditMenu (int x);
    void askCustomName (int sectionIndex);
    void askLength (int sectionIndex);
    void edited();
    void showRulerMenu (int x, bool free);
    juce::uint32 audibleMask() const;

    void paintLanes (juce::Graphics&, juce::Rectangle<int> clip);
    void paintSections (juce::Graphics&, juce::Rectangle<int> clip);
    void paintRuler (juce::Graphics&, juce::Rectangle<int> clip);
    void paintLaneHeaders (juce::Graphics&);
    void paintPlayhead (juce::Graphics&);
    void paintBoard (juce::Graphics&, juce::Rectangle<int> clip); // the two skins with the other layout
    void paintGridBox (juce::Graphics&);

    AudioEngine& engine;
    StemPeaks peaks;

    double viewStartBar = 0.0;
    double pxPerBar = 20.0;
    bool editMode = false;
    int hoverBoundary = -1; // the handle under the mouse
    bool follow = true;
    juce::uint32 followSuspendedUntil = 0;

    int selected = -1;
    int dragIndex = -1;  // boundary between dragIndex and dragIndex + 1 being dragged
    int previewBar = 0;
    bool scrubbing = false;

    // grid alignment (edit mode, drag on the ruler)
    enum class GridDrag { None, Move, Stretch };
    GridDrag gridDrag = GridDrag::None;
    pbc::TempoMap gridAtDown;
    double grabSeconds = 0.0, grabBar = 0.0;
    std::vector<double> onsets;
    void applyGridDrag (const juce::MouseEvent& e);
    bool gridLocked = true;       // locked again at every song and every time Edit is opened
    juce::String gridText() const;
    juce::Rectangle<int> gridBox() const; // on the ruler: padlock, tempo, bar 1. A click opens or closes the padlock

    int lastPlayheadX = -1000;
    bool folded = false;
    int lastCurrent = -2, lastPending = -2;
    juce::uint32 lastAudible = 0xffffffffu;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TimelineComponent)
};
