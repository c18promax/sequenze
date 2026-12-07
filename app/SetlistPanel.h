#pragma once
#include "Library.h"
#include "Ui.h"
#include <functional>

// Left column: the setlist (songs in order, with key, BPM and length) and the library of every
// imported song. Click a song to load it (while playing it is queued as "next").
class SetlistPanel : public juce::Component
{
public:
    explicit SetlistPanel (Library& lib);
    ~SetlistPanel() override;

    static constexpr int preferredWidth = 270;

    void refresh();                                   // library / setlists changed
    void lookAndFeelChanged() override;               // a new skin: colours and type again
    void setCurrent (const juce::String& songId, const juce::String& queuedId);
    juce::String currentSetlistId() const { return setlistId; }
    void selectSetlist (const juce::String& id);
    juce::String nextSongInSetlist (const juce::String& fromSongId, int direction) const;

    std::function<void (const juce::String& songId)> onSongChosen;
    std::function<void()> onImportMultitrack;
    std::function<void()> onNewEmptySong;
    std::function<void (const juce::String& songId)> onSongRemovedFromLibrary;
    std::function<void()> onSetlistSwitched;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class List;
    void showSetlistMenu();
    void showSongMenu (const juce::String& songId, bool inSetlist, int row);
    void showTransitionMenu (const juce::String& songId, juce::Rectangle<int> screenArea);
    void askName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done);
    void addToSetlist (const juce::String& songId);
    juce::StringArray visibleIds() const;

    Library& library;
    juce::String setlistId, currentId, queuedId;
    bool showingLibrary = false;

    juce::ComboBox setlistBox;
    ui::IconButton setlistMenuButton { ui::IconButton::Icon::Menu };
    ui::IconButton setlistTab { ui::IconButton::Icon::None, "SCALETTA" };
    ui::IconButton libraryTab { ui::IconButton::Icon::None, "LIBRERIA" };
    ui::IconButton importButton { ui::IconButton::Icon::None, "+ MULTITRACCIA" };
    ui::IconButton emptyButton { ui::IconButton::Icon::None, "+ VUOTA" };
    juce::TextEditor search;
    juce::Viewport viewport;
    std::unique_ptr<List> list;

    friend class List;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SetlistPanel)
};
