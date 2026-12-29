#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

class MainComponent;

// The menus at the top of the Mac's screen: File, Modifica, Riproduzione, Vista, Finestra, Aiuto. Everything here can
// also be done in the window; elsewhere (no bar at the top of the screen) the window's own Menu is enough.
class MenuBar : public juce::MenuBarModel, private juce::ApplicationCommandTarget, private juce::Timer
{
public:
    MenuBar (MainComponent& m, juce::DocumentWindow& w, std::function<void()> cover);
    ~MenuBar() override;

    void attach(); // Mac: up it goes

    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int index, const juce::String& name) override;
    void menuItemSelected (int, int) override {} // the commands do it

private:
    enum Command
    {
        about = 1, preferences,
        newSong, newEmpty, addTracks, newSetlist, songInfo, relink, showFolder,
        undo, redo, cut, copy, paste, selectAll, edit,
        play, toStart, fade, loopPart, clickFirst, pad, nextSong, previousSong,
        timeline, setlist, library, zoomIn, zoomOut, zoomReset, bold,
        keyMap, midiMap, minimise, fillScreen, fullScreen,
        shortcuts, releases, diagnosis,
        lastCommand = diagnosis,
        firstSkin = 100
    };

    juce::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }
    void getAllCommands (juce::Array<juce::CommandID>&) override;
    void getCommandInfo (juce::CommandID, juce::ApplicationCommandInfo&) override;
    bool perform (const InvocationInfo&) override;
    void timerCallback() override;
    void showAbout();
    void showShortcuts();
    static juce::TextEditor* textInFocus();

    MainComponent& main;
    juce::DocumentWindow& window;
    std::function<void()> coverScreen;
    juce::ApplicationCommandManager manager;
    juce::String lastState;
};
