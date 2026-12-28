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

    static constexpr int preferredWidth = 300;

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
    std::function<void (const juce::String& songId)> onExport; // the song's ".sequenza" file
    std::function<void (const juce::String& songId, juce::Rectangle<int> screenArea)> onKeyMenu; // the key of a song was pressed
    std::function<void (const juce::String& songId, const juce::String& otherId)> onMerge;       // the same song, twice in the library
    void setPreparing (const juce::String& songId, int percent); // a key being made
    void setSort (int s);                              // the library: 0 title, 1 author, 2 album, 3 BPM, 4 key
    int sort() const { return sortBox.getSelectedId() - 1; }
    std::function<void()> onSortChanged;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    friend class MenuBar;
    class List;
    void showSetlistMenu();
    void askNewSetlist (const juce::String& firstSong); // asks its name; the song goes into it
    juce::StringArray emptySetlists() const;
    void removeSetlists (const juce::StringArray& ids);
    void showSongMenu (const juce::String& songId, bool inSetlist, int row);
    void showTransitionMenu (const juce::String& songId, juce::Rectangle<int> screenArea);
    void askName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done);
    void addToSetlist (const juce::String& songId);
    juce::StringArray visibleIds() const; // songs, and "#name" for the title of a group
    bool isClosed (const juce::String& group) const;
    void fold (const juce::String& group);
    juce::String groupOf (const pbc::Song& s) const;

    Library& library;
    struct KeyShown { juce::String text; bool original = true, ready = true; };
    KeyShown keyShown (const juce::String& songId, const pbc::Song& s) const; // the one it plays in, in this setlist
    juce::String preparingId;
    int preparingPercent = 0;
    juce::String setlistId, currentId, queuedId;
    bool showingLibrary = false;

    juce::ComboBox setlistBox;
    ui::IconButton setlistMenuButton { ui::IconButton::Icon::Menu };
    ui::IconButton switchButton; // board: "+ Libreria", and back
    void resizedBoard();
    ui::IconButton setlistTab { ui::IconButton::Icon::None, "Scaletta" };
    ui::IconButton libraryTab { ui::IconButton::Icon::None, "Libreria" };
    ui::IconButton importButton { ui::IconButton::Icon::None, "+ Tracce" };
    ui::IconButton emptyButton { ui::IconButton::Icon::None, "+ Click e pad" };
    juce::TextEditor search;
    juce::ComboBox sortBox;
    juce::StringArray closedGroups; // folded, by "sort|name"
    juce::Viewport viewport;
    std::unique_ptr<List> list;

    friend class List;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SetlistPanel)
};
