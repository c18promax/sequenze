#include "MenuBar.h"
#include "MainComponent.h"
#include "SettingsView.h"

using juce::KeyPress;

MenuBar::MenuBar (MainComponent& m, juce::DocumentWindow& w, std::function<void()> cover) : main (m), window (w), coverScreen (std::move (cover))
{
    manager.registerAllCommandsForTarget (this);
    manager.setFirstCommandTarget (this);
    setApplicationCommandManagerToWatch (&manager);
}

MenuBar::~MenuBar()
{
    stopTimer();
   #if JUCE_MAC
    if (getMacMainMenu() == this) setMacMainMenu (nullptr);
   #endif
    setApplicationCommandManagerToWatch (nullptr);
}

void MenuBar::attach()
{
   #if JUCE_MAC
    juce::PopupMenu app;
    app.addCommandItem (&manager, about);
    app.addSeparator();
    app.addCommandItem (&manager, preferences);
    setMacMainMenu (this, &app);
    startTimer (400);
   #endif
}

// What can be done, and the ticks, change with the song: the bar is told when they do
void MenuBar::timerCallback()
{
    juce::String state;
    juce::Array<juce::CommandID> ids;
    getAllCommands (ids);
    for (auto id : ids)
    {
        juce::ApplicationCommandInfo info (id);
        getCommandInfo (id, info);
        state << info.shortName << info.flags << "|";
    }
    if (state == lastState) return;
    lastState = state;
    menuItemsChanged();
}

juce::TextEditor* MenuBar::textInFocus()
{
    return dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent());
}

juce::StringArray MenuBar::getMenuBarNames() { return { "File", "Modifica", "Riproduzione", "Vista", "Finestra", "Aiuto" }; }

juce::PopupMenu MenuBar::getMenuForIndex (int index, const juce::String&)
{
    juce::PopupMenu m;
    auto add = [&] (std::initializer_list<int> ids) { for (int id : ids) if (id == 0) m.addSeparator(); else m.addCommandItem (&manager, id); };
    switch (index)
    {
        case 0: add ({ newSong, newEmpty, addTracks, 0, newSetlist, 0, songInfo, relink, 0, showFolder }); break;
        case 1: add ({ undo, redo, 0, cut, copy, paste, selectAll, 0, edit, keyMap, midiMap }); break;
        case 2: add ({ play, toStart, fade, loopPart, 0, clickFirst, pad, 0, nextSong, previousSong }); break;
        case 3:
        {
            add ({ setlist, library, timeline, 0 });
            juce::PopupMenu skins;
            for (int k = 0; k < ui::skinCount; ++k) skins.addCommandItem (&manager, firstSkin + k);
            m.addSubMenu ("Skin", skins);
            add ({ bold, 0, zoomIn, zoomOut, zoomReset });
            break;
        }
        case 4: add ({ minimise, fillScreen, fullScreen }); break;
        case 5: add ({ shortcuts, releases, 0, diagnosis }); break;
        default: break;
    }
    return m;
}

void MenuBar::getAllCommands (juce::Array<juce::CommandID>& ids)
{
    for (int i = 1; i <= lastCommand; ++i) ids.add (i);
    for (int k = 0; k < ui::skinCount; ++k) ids.add (firstSkin + k);
}

void MenuBar::getCommandInfo (juce::CommandID id, juce::ApplicationCommandInfo& r)
{
    const auto cmd = juce::ModifierKeys::commandModifier, shift = juce::ModifierKeys::shiftModifier, alt = juce::ModifierKeys::altModifier, ctrl = juce::ModifierKeys::ctrlModifier;
    const bool song = main.currentSongId.isNotEmpty(), playing = main.engine.isPlaying() || main.deckAudible();
    bool missing = false; // (as found when the song was loaded: this is asked often, no disk here)
    for (int i = 0; i < main.engine.numStems(); ++i) missing |= main.engine.isStemMissing (i);
    const bool dialog = juce::Component::getNumCurrentlyModalComponents() > 0;
    auto* text = textInFocus();
    auto set = [&] (const char* name, bool active = true, bool ticked = false)
    {
        r.setInfo (name, {}, "Sequenze", 0);
        r.setActive (active && ! dialog);
        r.setTicked (ticked);
    };
    auto key = [&r] (int code, int mods) { r.addDefaultKeypress (code, juce::ModifierKeys (mods)); };
    if (id >= firstSkin)
    {
        r.setInfo (ui::skinName ((ui::Skin) (id - firstSkin)), {}, "Sequenze", 0);
        r.setActive (! dialog);
        r.setTicked (main.settings.skin == id - firstSkin);
        return;
    }
    switch (id)
    {
        case about:        set ("Informazioni su Sequenze"); break;
        case preferences:  set ("Impostazioni..."); key (',', cmd); break;

        case newSong:      set ("Nuova canzone dalle tracce..."); key ('n', cmd); break;
        case newEmpty:     set ("Nuova canzone solo click e pad..."); key ('n', cmd | shift); break;
        case addTracks:    set ("Aggiungi tracce...", main.canAddTracks()); key ('a', cmd | shift); break;
        case newSetlist:   set ("Nuova scaletta..."); key ('n', cmd | alt); break;
        case songInfo:     set ("Questa canzone...", song); key ('i', cmd); break;
        case relink:       set ("Ricollega i file mancanti...", missing); break;
        case showFolder:   set ("Mostra la libreria nel Finder"); break;

        // in a field they are about its text, dialogs included
        case undo:         set ("Annulla", ! main.undoStack.empty() || main.changing); if (text != nullptr) r.setActive (true); key ('z', cmd); break;
        case redo:         set ("Ripeti", ! main.redoStack.empty()); if (text != nullptr) r.setActive (true); key ('z', cmd | shift); break;
        case cut:          set ("Taglia"); r.setActive (text != nullptr); key ('x', cmd); break;
        case copy:         set ("Copia"); r.setActive (text != nullptr); key ('c', cmd); break;
        case paste:        set ("Incolla"); r.setActive (text != nullptr); key ('v', cmd); break;
        case selectAll:    set ("Seleziona tutto"); r.setActive (text != nullptr); key ('a', cmd); break;
        case edit:         set ("Modifica le parti", song, main.editButton.isOn()); key ('e', cmd); break;

        // (Space, Home, L, the page keys work in the window: here they would fire while one writes)
        case play:         set (playing ? "Pausa" : "Play", song); break;
        case toStart:      set ("Torna all'inizio", song); break;
        case fade:         set (main.engine.isSequenceFaded() ? "Riporta la sequenza" : "Sfuma la sequenza", song && playing); break;
        case loopPart:     set ("Ripeti questa parte", song && main.engine.currentBlock() >= 0, song && main.engine.isBlockLooped (main.engine.currentBlock())); break;
        case clickFirst:   set ("Prima solo il click", song && ! playing, main.engine.isClickFirst()); break;
        case pad:          set ("Pad", true, main.padButton.isOn()); break;
        case nextSong:     set ("Canzone successiva", song); break;
        case previousSong: set ("Canzone precedente", song); break;

        case setlist:      set ("Scaletta", true, main.setlistPanel.setlistTab.isOn()); key ('1', cmd); break;
        case library:      set ("Libreria", true, main.setlistPanel.libraryTab.isOn()); key ('2', cmd); break;
        case timeline:     set ("Timeline", song, ! main.settings.timelineHidden); key ('t', cmd); break;
        case zoomIn:       set ("Ingrandisci"); key ('+', cmd); break;
        case zoomOut:      set ("Riduci"); key ('-', cmd); break;
        case zoomReset:    set ("Dimensioni reali"); key ('0', cmd); break;
        case bold:         set ("Testi in grassetto", true, main.settings.boldText); break;

        case minimise:     set ("Contrai", ! main.coveringScreen); break; // (Cmd M is the MIDI map, as in Live)
        case keyMap:       set ("Mappatura tasti", song, main.mapMode == MainComponent::MapMode::Key); key ('k', cmd); break;
        case midiMap:      set ("Mappatura MIDI", song, main.mapMode == MainComponent::MapMode::Midi); key ('m', cmd); break;
        case fillScreen:   set (main.isScreenFilled != nullptr && main.isScreenFilled() ? "Finestra piccola" : "Finestra grande", ! main.coveringScreen); break;
        case fullScreen:   set (main.coveringScreen ? "Esci da tutto schermo" : "Tutto schermo"); key ('f', cmd | ctrl); break;

        case shortcuts:    set ("Scorciatoie da tastiera"); key ('/', cmd); break;
        case releases:     set ("Novita' e versioni"); break;
        case diagnosis:    set ("Mostra il file di diagnosi"); break;
        default: break;
    }
}

bool MenuBar::perform (const InvocationInfo& info)
{
    if (auto* t = textInFocus())
        switch (info.commandID)
        {
            case undo:      t->undo(); return true;
            case redo:      t->redo(); return true;
            case cut:       t->cutToClipboard(); return true;
            case copy:      t->copyToClipboard(); return true;
            case paste:     t->pasteFromClipboard(); return true;
            case selectAll: t->selectAll(); return true;
            default: break;
        }
    if (juce::Component::getNumCurrentlyModalComponents() > 0) return true; // first the question that is open
    auto press = [] (ui::IconButton& b) { b.setOn (! b.isOn()); b.onClick(); };
    auto zoom = [this] (int by)
    {
        const auto& steps = MainComponent::zoomSteps();
        const int next = by == 0 ? 100 : steps[juce::jlimit (0, steps.size() - 1, steps.indexOf (main.settings.zoom) + by)];
        if (MainComponent::zoomFits (next)) { main.setZoom (next); main.saveAppSettings(); }
    };
    if (info.commandID >= firstSkin)
    {
        main.settings.skin = info.commandID - firstSkin;
        main.saveAppSettings();
        main.setSkin (main.settings.skin);
        return true;
    }
    switch (info.commandID)
    {
        case about:        showAbout(); break;
        case preferences:  showSettingsWindow (main); break;
        case newSong:      main.chooseFiles(); break;
        case newEmpty:     main.askEmptySong(); break;
        case addTracks:    if (main.canAddTracks()) main.chooseTracksToAdd(); break;
        case newSetlist:   main.setlistPanel.askNewSetlist ({}); break;
        case songInfo:     showSongWindow (main); break;
        case relink:       main.chooseRelinkFolder(); break;
        case showFolder:   main.library.rootFolder().startAsProcess(); break;
        case undo:         main.undo(); break;
        case redo:         main.redo(); break;
        case edit:         press (main.editButton); break;
        case play:         main.togglePlay(); break;
        case toStart:      main.rewindButton.onClick(); break;
        case fade:         main.fadeButton.onClick(); break;
        case loopPart:     main.engine.toggleBlockLoop (main.engine.currentBlock()); main.wake(); break;
        case clickFirst:   press (main.clickFirstButton); break;
        case pad:          press (main.padButton); break;
        case nextSong:     main.queueRelative (+1); break;
        case previousSong: main.queueRelative (-1); break;
        case setlist:      main.setlistPanel.setlistTab.onClick(); break;
        case library:      main.setlistPanel.libraryTab.onClick(); break;
        case timeline:     main.setTimelineHidden (! main.settings.timelineHidden); main.saveAppSettings(); break;
        case zoomIn:       zoom (+1); break;
        case zoomOut:      zoom (-1); break;
        case zoomReset:    zoom (0); break;
        case bold:         main.setBoldText (! main.settings.boldText); main.saveAppSettings(); break;
        case keyMap:       main.setMapMode (MainComponent::MapMode::Key); break;
        case midiMap:      main.setMapMode (MainComponent::MapMode::Midi); break;
        case minimise:     window.setMinimised (true); break;
        case fillScreen:   if (main.onFillScreen) main.onFillScreen(); break;
        case fullScreen:   coverScreen(); break;
        case shortcuts:    showShortcuts(); break;
        case releases:     juce::URL ("https://github.com/c18promax/sequenze/releases").launchInDefaultBrowser(); break;
        case diagnosis:    MainComponent::diagnosisFile().create(); MainComponent::diagnosisFile().revealToUser(); break;
        default: return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Two small cards
// ---------------------------------------------------------------------------------------------
namespace
{
struct AboutCard : juce::Component
{
    AboutCard() { setSize (320, 234); }
    void paint (juce::Graphics& g) override
    {
        const int size = 104;
        g.drawImage (ui::appIcon (ui::currentSkin, size * 2), juce::Rectangle<float> ((float) (getWidth() - size) * 0.5f, 0.0f, (float) size, (float) size));
        g.setColour (ui::col::text);
        g.setFont (ui::font (22.0f, true));
        g.drawText (PBC_APP_NAME, 0, 116, getWidth(), 28, juce::Justification::centred);
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (14.0f));
        g.drawText ("Versione " JUCE_APPLICATION_VERSION_STRING, 0, 146, getWidth(), 20, juce::Justification::centred);
       #if PBC_FREE_PITCH
        g.drawText ("Tonalita': Signalsmith Stretch (MIT)", 0, 170, getWidth(), 20, juce::Justification::centred);
        g.drawText ("Voci guida: elevenlabs.io", 0, 192, getWidth(), 20, juce::Justification::centred);
       #endif
    }
};

struct ShortcutCard : juce::Component
{
    static constexpr int row = 27;
    struct Line { const char *what, *key; };
    static const std::vector<Line>& lines()
    {
       #if JUCE_MAC
        #define PBC_CMD "Cmd "
        #define PBC_HOME "Fn sinistra"
        #define PBC_PAGE "Fn giu' / su"
       #else
        #define PBC_CMD "Ctrl "
        #define PBC_HOME "Home"
        #define PBC_PAGE "Pag giu' / su"
       #endif
        static const std::vector<Line> l { { "Play / pausa", "Spazio" }, { "Torna all'inizio", PBC_HOME }, { "Apri / chiudi la timeline", "Tab" }, { "Vai a una parte", "1 - 9" }, { "Ripeti questa parte", "L" },
                                           { "Canzone dopo / prima", PBC_PAGE }, { "Comando a voce", "V" }, { "Annulla / ripeti", PBC_CMD "Z / " PBC_CMD "Y" },
                                           { "Zoom", PBC_CMD "+ / - / 0" }, { "Mappatura tasti / MIDI", PBC_CMD "K / " PBC_CMD "M" }, { "In Edit: batti l'uno", "T" }, { "In Edit: nuova parte", "P" }, { "In Edit: sposta la griglia", "Frecce" } };
        return l;
    }
    ShortcutCard() { setSize (380, (int) lines().size() * row); }
    void paint (juce::Graphics& g) override
    {
        int y = 0;
        for (const auto& l : lines())
        {
            g.setColour (ui::col::text);
            g.setFont (ui::font (14.0f));
            g.drawText (l.what, 0, y, 210, row, juce::Justification::centredLeft);
            g.setColour (ui::col::textDim);
            g.setFont (ui::font (14.0f, true));
            g.drawText (l.key, 200, y, getWidth() - 200, row, juce::Justification::centredRight);
            y += row;
        }
    }
};

void showCard (const juce::String& title, juce::Component* card, juce::Component& over)
{
    auto* w = new ui::Dialog (title, {}, &over);
    std::shared_ptr<juce::Component> keep (card);
    w->addCustomComponent (card);
    w->addButton ("Chiudi", 0, KeyPress (KeyPress::returnKey), KeyPress (KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([keep] (int) {}), true);
}
}

void MenuBar::showAbout() { showCard ({}, new AboutCard(), main); }
void MenuBar::showShortcuts() { showCard ("Scorciatoie", new ShortcutCard(), main); }
