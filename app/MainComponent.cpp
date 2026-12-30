#include "MainComponent.h"
#if PBC_FREE_PITCH
 #include "PublicKey.h"
 #include "VoiceEn.h"
 #include "VoiceIt.h"
#else
 #include "GuideKitData.h"
#endif
#include "SettingsView.h"
#include "Parts.h"

namespace
{
juce::String formatClock (double seconds)
{
    const int s = (int) juce::jmax (0.0, seconds);
    return juce::String::formatted ("%02d:%02d", s / 60, s % 60);
}

juce::String formatShort (double seconds)
{
    const int s = (int) juce::jmax (0.0, std::floor (seconds));
    return juce::String::formatted ("%d:%02d", s / 60, s % 60);
}

} // namespace

// Nothing loaded yet: the two ways to start, in the middle of the window.
class WelcomePanel : public juce::Component
{
public:
    explicit WelcomePanel (MainComponent& o)
    {
        files.setFontSize (14.0f);
        empty.setFontSize (14.0f);
        files.setOn (true); // the main way in
        files.onClick = [&o] { o.setlistPanel.onImportMultitrack(); };
        empty.onClick = [&o] { o.setlistPanel.onNewEmptySong(); };
        addAndMakeVisible (files);
        addAndMakeVisible (empty);
    }
    void paint (juce::Graphics& g) override
    {
        if (! ui::glass) g.fillAll (ui::col::bg);
        const int cy = getHeight() / 2 - 80;
        g.setColour (ui::col::text);
        g.setFont (ui::heavy (26.0f));
        g.drawText ("Trascina qui le tracce di una canzone", 0, cy, getWidth(), 36, juce::Justification::centred, true);
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (15.0f));
        g.drawText ("Anche la cartella intera. WAV, AIFF, MP3, FLAC, M4A.", 0, cy + 40, getWidth(), 22, juce::Justification::centred, true);
    }
    void resized() override
    {
        const int y = getHeight() / 2 + 8, w = 190;
        files.setBounds (getWidth() / 2 - w - 6, y, w, 44);
        empty.setBounds (getWidth() / 2 + 6, y, w, 44);
    }

private:
    ui::IconButton files { ui::IconButton::Icon::None, "Scegli i file..." }, empty { ui::IconButton::Icon::None, "Solo click e pad" };
};

// ---------------------------------------------------------------------------------------------

MainComponent::MainComponent()
{
    {
        // the card chosen last time (UMC1820...), its rate and buffer; first run: the default output, 512 samples
        const auto saved = juce::XmlDocument::parse (audioStateFile());
        deviceManager.initialise (0, 64, saved.get(), true); // opens every output the card has (built-in Mac: 2)
        if (saved == nullptr)
        {
            auto setup = deviceManager.getAudioDeviceSetup();
            setup.bufferSize = 512; // playback needs no low latency: room for MainStage and the disk
            deviceManager.setAudioDeviceSetup (setup, true);
        }
    }
    deviceManager.addAudioCallback (&blockClock);     // before any engine: it numbers the device blocks
    deviceManager.addChangeListener (this);
    setWantsKeyboardFocus (true);
    setOpaque (true);

    addAndMakeVisible (setlistPanel);
    addAndMakeVisible (sectionBar);
    addAndMakeVisible (timeline);
    addAndMakeVisible (mixer);
    for (auto* b : { &keyButton, &padButton, &padMoreButton, &clickFirstButton, &rewindButton, &playButton, &fadeButton, &editButton, &keyMapButton, &midiMapButton, &menuButton,
                     &followButton, &zoomOutButton, &zoomInButton, &fitButton })
        addAndMakeVisible (b);
    padMoreButton.onClick = [this] { showPadPanel(); };

    padButton.setToggleable (true);
    padButton.setOnColour (juce::Colour (0xff8fb8ff));
    keyButton.setToggleable (true);
    keyButton.setOnColour (juce::Colour (0xffd4a72c)); // lit when the song is transposed
    keyButton.onClick = [this] { showKeyMenu (currentSongId, keyButton.getScreenBounds()); };
    keyMapButton.setOnColour (juce::Colour (0xffff8126));
    midiMapButton.setOnColour (juce::Colour (0xff5b93f5));
    keyMapButton.setKeepColour (true);
    midiMapButton.setKeepColour (true);
    keyMapButton.onClick = [this] { setMapMode (MapMode::Key); };
    midiMapButton.onClick = [this] { setMapMode (MapMode::Midi); };
    surface.onMessage = [this] (const juce::MidiMessage& msg) { mapMidi (msg); };
    editButton.setToggleable (true);
    editButton.setOnColour (ui::col::warn);
    followButton.setToggleable (true);
    followButton.setOn (true);
    followButton.setFontSize (10.0f);
    fitButton.setFontSize (10.0f);
    zoomOutButton.setFontSize (14.0f);
    zoomInButton.setFontSize (14.0f);

    padButton.onClick = [this]
    {
        if (padButton.isOn() && engine.padLoading())
        {
            engine.setPadWanted (true); // starts as soon as it is loaded
            return;
        }
        if (padButton.isOn() && ! engine.hasPad())
        {
            padButton.setOn (false);
            showPadPanel(); // e.g. a minor key or an empty song: pick the key
            return;
        }
        engine.setPadPlaying (padButton.isOn());
    };
    rewindButton.onClick = [this] { if (deckAudible()) retireDeck(); engine.stopClickFirst(); engine.stop(); repaint(); };
    clickFirstButton.setToggleable (true);
    clickFirstButton.setOnColour (ui::col::accent);
    clickFirstButton.onClick = [this]
    {
        // the click alone first (the band starts), then Play starts the sequence on the next downbeat
        if (engine.isClickFirst())
            engine.stopClickFirst();
        else if (! engine.isPlaying() && ! deckAudible())
        {
            engine.startClickFirst();
            transientStatus = engine.isClickFirst() ? "Premi Play: la sequenza parte dopo una battuta" : juce::String();
        }
        clickFirstButton.setOn (engine.isClickFirst());
    };
    playButton.onClick = [this] { togglePlay(); };
    fadeButton.setToggleable (true);
    fadeButton.setOnColour (ui::col::warn);
    addChildComponent (voiceBadge);
    fadeButton.onClick = [this]
    {
        if (juce::ModifierKeys::currentModifiers.isShiftDown())
            engine.fadeOutAndStop (4.0);     // shift: fade everything and stop
        else if (engine.isSequenceFaded())
            engine.fadeInSequence();         // back where it is
        else
            engine.fadeOutSequence (4.0);    // the click goes on
    };
    editButton.onClick = [this]
    {
        timeline.setEditMode (editButton.isOn());
        sectionBar.setEditMode (editButton.isOn());
        if (editButton.isOn()) scanRhythm(); // what the grid snaps to
    };
    timeline.onTap = [this] { tapOne(); };
    menuButton.onClick = [this] { showMenu(); };
    followButton.onClick = [this] { timeline.setFollow (followButton.isOn()); };
    timelineButton.setFontSize (11.0f);
    timelineButton.setBare (true);
    timelineButton.setAlignLeft (false); // triangle and word in the middle of the button
    timelineButton.onClick = [this] { setTimelineHidden (! settings.timelineHidden); saveAppSettings(); };
    addAndMakeVisible (timelineButton);
    zoomOutButton.onClick = [this] { timeline.zoomBy (1.0 / 1.4); };
    zoomInButton.onClick = [this] { timeline.zoomBy (1.4); };
    fitButton.onClick = [this] { timeline.zoomToFit(); };

    clickFirstButton.setTooltip ("Prima solo il click, poi Play: la sequenza parte dopo una battuta");
    rewindButton.setTooltip ("Torna all'inizio");
    playButton.setTooltip ("Play / pausa (spazio)");
    fadeButton.setTooltip ("Sfuma la sequenza, il click continua (con Shift sfuma e ferma)");
    keyButton.setTooltip ("Tonalita' e trasposizione");
    padButton.setTooltip ("Pad acceso / spento");
    padMoreButton.setTooltip ("Suono, tonalita', volume e cutoff del pad");
    keyMapButton.setTooltip ("Dai un tasto del computer a un comando");
    midiMapButton.setTooltip ("Dai un controllo MIDI a un comando");
    editButton.setTooltip ("Modifica le parti e la griglia");
    followButton.setTooltip ("La timeline segue la musica");
    fitButton.setTooltip ("Tutta la canzone");

    mixer.onGuideChannel = [this] (int ch) { settings.guideChannel = ch; saveAppSettings(); };
    mixer.onClickChannel = [this] (int ch) { settings.clickChannel = ch; saveAppSettings(); };
    mixer.onPadOutput = [this] (int pair) { settings.padPair = pair; saveAppSettings(); };
    mixer.onMasterLevel = [this] (float db) { settings.masterDb = db; }; // saved with the rest, once a second
    mixer.onClickOptions = [this] (juce::Component& b) { showClickOptions (b); };
    mixer.onGuideChoiceChanged = [this] { syncCurrentSong(); };
    mixer.onRemoveTrack = [this] (int i) { askRemoveTrack (i); };
    timeline.onRemoveTrack = [this] (int i) { askRemoveTrack (i); };
    timeline.onRenameTrack = [this] (int i) { askRenameTrack (i); };
    mixer.onRenameTrack = [this] (int i) { askRenameTrack (i); };
    timeline.onMoveTrack = [this] (int from, int to) { if (mixer.onMoveTrack) mixer.onMoveTrack (from, to); };
    mixer.onMoveTrack = [this] (int from, int to)
    {
        if (engine.isPlaying() || deckAudible())
        {
            transientStatus = "Ferma per spostare";
            repaint();
            return;
        }
        if (engine.songForEditing().moveTrack (engine.stemTrackIndex (from), engine.stemTrackIndex (to)))
        {
            reloadCurrentSong ("Traccia spostata");
            syncCurrentSong();
        }
    };
    timeline.onLoopsChanged = [this] { mixer.rebuild(); };
    timeline.onAddLoops = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Loop (shaker, tamburello, percussioni...)", lastFolder,
                                                       "*.wav;*.mp3;*.aif;*.aiff;*.flac;*.m4a");
        juce::Component::SafePointer<MainComponent> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems, [safe] (const juce::FileChooser& fc)
        {
            if (safe == nullptr) return;
            juce::StringArray msg;
            for (const auto& f : fc.getResults())
            {
                const auto r = safe->engine.addLoopLane (f);
                msg.add (f.getFileNameWithoutExtension() + ": " + r.message);
                safe->lastFolder = f.getParentDirectory();
            }
            if (! msg.isEmpty()) safe->transientStatus = msg.joinIntoString ("  -  ");
            safe->mixer.rebuild();
            safe->timeline.resized();
            safe->timeline.repaint();
        });
    };
    sectionBar.onBlockClicked = [this] (int k)
    {
        if (engine.isPlaying())
            engine.requestBlockJump (k);
        else
            engine.locateBlock (k);
    };
    sectionBar.onArrangementEdited = [this] { repaint (headerBounds()); timeline.arrangementChanged(); };
    timeline.onStructureChanged = [this]
    {
        engine.songForEditing().userEditedStructure = true; // the analysis won't overwrite it any more
        sectionBar.repaint();
    };
    timeline.onGridChanged = [this] { sectionBar.songChanged(); repaint (headerBounds()); };

    setlistPanel.onSongChosen = [this] (const juce::String& id) { loadSongById (id); };
    library.onSongSaved = [this] (const juce::String& id) { sidecars.changed (id); };
    setlistPanel.onExport = [this] (const juce::String& id) // the file, in the Finder: written now if it has to be
    {
        if (id == currentSongId) syncCurrentSong();
        sidecars.write (id);
        const auto f = sidecars.fileFor (id);
        if (f.existsAsFile()) f.revealToUser();
        else if (! songinfo::Writer::writes) transientStatus = "I file .sequenza li scrive solo Sequenze";
        else transientStatus = "La cartella del multitraccia non si trova, o non ci si puo' scrivere";
    };
    setlistPanel.onImportMultitrack = [this] { chooseFiles(); };
    setlistPanel.onNewEmptySong = [this] { askEmptySong(); };
    setlistPanel.onKeyMenu = [this] (const juce::String& id, juce::Rectangle<int> area) { showKeyMenu (id, area); };
    setlistPanel.onMerge = [this] (const juce::String& a, const juce::String& b) { askMerge (a, b); };
    setlistPanel.onSongRemovedFromLibrary = [this] (const juce::String& id)
    {
        sidecars.removed (id);
        if (id == currentSongId) { currentSongId.clear(); updateWelcome(); }
        if (id == queuedSongId) queuedSongId.clear();
        analysisQueue.removeString (id);
    };
    setlistPanel.onSetlistSwitched = [this]
    {
        saveAppSettings();
       #if PBC_FREE_PITCH
        prepareMissingKeys();
       #endif
    };
    setlistPanel.onSortChanged = [this] { saveAppSettings(); };

    AudioEngine::cacheFolder = Library::appDataFolder().getChildFile ("Onde");
    disk::Copies::get().open (Library::appDataFolder().getChildFile ("Copie"));
    setPadSounds ({}); // the app's own pad is there from the first launch
    library.loadAll();
    sidecars.load();
    loadAppSettings();
    if (settings.voiceOn) // when the window is up: opening a card takes a moment
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::MessageManager::callAsync ([safe] { if (safe != nullptr) safe->applyVoice(); });
    }
    applyMidiClock(); // MIDI clock to the outputs chosen last time
   #if PBC_FREE_PITCH
    prepareMissingKeys();
    pass.load (permit::today());
    openShelf();
    if (codeNeeded() && (! pass.canPlay() || pass.daysLeft() <= 7))
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (600, [safe]
        {
            if (safe == nullptr) return;
            if (! safe->pass.canPlay()) safe->askCode();
            else safe->transientStatus = safe->pass.daysLeft() == 1 ? juce::String ("Ultimo giorno di prova") : "Prova: ancora " + juce::String (safe->pass.daysLeft()) + " giorni";
        });
    }
   #endif

    updateWelcome();
    setSize (1440, 860);
    vblank = std::make_unique<juce::VBlankAttachment> (this, [this] { drawFrame(); });
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    vblank.reset();
    opening.reset();
    deckOpening.reset();
    voice.reset();
    if (padCallout != nullptr)
        delete padCallout.getComponent(); // the pad panel talks to this component
    deviceManager.removeChangeListener (this);
    stopTimer();
    nextDeck.reset();
    retiringDecks.clear();
    deviceManager.removeAudioCallback (&blockClock);
    syncCurrentSong();
    sidecars.flush();
    library.onSongSaved = nullptr;
    saveAppSettings();
    modelDownload.reset();
    analyzer.reset();
    transposer.reset();
    peakBuilder.reset();
}

// ---------------------------------------------------------------------------------------------
// Layout and painting
// ---------------------------------------------------------------------------------------------

// Equilibrio V2 and Orologio, measured on the drawing (1440 x 900): the same places in both. On a low window everything
// is a little tighter, so that the waves keep some room.
void MainComponent::resizedBoard()
{
    const int W = getWidth(), H = getHeight();
    const bool small = H < 760;
    ui::metrics.small = small;
    ui::metrics.rulerH = small ? 30 : 36;
    ui::metrics.sectionH = small ? 26 : 32;
    ui::metrics.nameRowsH = small ? 31 : 37;
    const int headH = small ? 104 : 140, bottomH = small ? 68 : 96, space = small ? 10 : 16, top = small ? 10 : 16;
    const int leftW = 288, x0 = 16 + leftW + 16, w = W - 16 - x0;

    const int cy = small ? 52 : 68;
    clickFirstButton.setBounds (W - 306, cy - 28, 56, 56);
    rewindButton.setBounds (W - 242, cy - 28, 56, 56);
    playButton.setBounds (W - 178, cy - 38, 76, 76);
    fadeButton.setBounds (W - 88, cy - 28, 56, 56);
    const int clockW = small ? 136 : 164;
    boardClock = { W - 332 - clockW, cy - 38, clockW, 94 };
    infoArea = { x0 + 16, cy - 38, juce::jmax (100, boardClock.getX() - 16 - x0 - 16), 70 };
    boardSub = { x0 + 18, cy + (small ? 24 : 32), infoArea.getWidth(), 22 };
    boardHeader = { x0, 0, W - x0, headH };

    const int by = H - (small ? 34 : 48), d = small ? 52 : 60;
    for (const auto& [b, x] : { std::pair<ui::IconButton*, int> { &menuButton, 62 }, { &midiMapButton, 127 }, { &keyMapButton, 193 }, { &editButton, 258 }, { &padButton, 324 }, { &keyButton, 389 } })
        b->setBounds (W - x - d / 2, by - d / 2, d, d);
    if (welcome != nullptr) padButton.setBounds (midiMapButton.getBounds()); // no song: only Pad and Menu
    padMoreButton.setBounds (padButton.getBounds().getCentreX() + (small ? 13 : 12), padButton.getY() - 4, 24, 24);
    padMoreButton.toFront (false);
    const bool hidden = settings.timelineHidden || welcome != nullptr;
    for (auto* b : { &fitButton, &zoomInButton, &zoomOutButton, &followButton }) b->setVisible (! hidden);
    timelineButton.setIcon (hidden ? ui::IconButton::Icon::TriRight : ui::IconButton::Icon::TriDown);
    boardFooter = { 0, H - bottomH, W, bottomH };
    // the timeline's own buttons: at the bottom right of its card; in a low window in the bottom row, so no lane is lost
    auto placeTools = [&] (juce::Rectangle<int> t)
    {
        const int zh = t.getHeight();
        fitButton.setBounds (t.removeFromRight (68));
        for (const auto& [b, bw] : { std::pair<ui::IconButton*, int> { &zoomInButton, zh }, { &zoomOutButton, zh }, { &followButton, 76 } })
        {
            t.removeFromRight (8);
            b->setBounds (t.removeFromRight (bw));
        }
    };
    int statusEnd = keyButton.getX() - 16;
    if (small && ! hidden)
    {
        placeTools ({ statusEnd - 260, by - 15, 252, 30 });
        statusEnd = followButton.getX() - 16;
    }
    boardStatus = { 32, by - 10, statusEnd - 32, 20 };

    const juce::Rectangle<int> left (16, top, leftW, H - bottomH - top);
    setlistPanel.setBounds (left);
    timeline.setVisible (welcome == nullptr);
    boardCards = { left };
    juce::Rectangle<int> area (x0, headH, w, H - bottomH - headH);
    if (welcome != nullptr)
    {
        boardCards.push_back (area);
        welcome->setBounds (area.reduced (2));
    }
    else
    {
        juce::Rectangle<int> parts, mix;
        if (hidden)
        {
            const int bar = juce::jlimit (78, 150, area.getHeight() / 4);
            parts = area.removeFromTop (bar + 4 + TimelineComponent::lanesTopFixed() + 2);
            area.removeFromTop (space);
            mix = area;
            auto in = parts.withTrimmedLeft (16).withTrimmedRight (16).withTrimmedTop (2);
            sectionBar.setBounds (in.removeFromTop (bar));
            timeline.setBounds (in.withTrimmedRight (8).withHeight (TimelineComponent::lanesTopFixed()));
        }
        else
        {
            mix = area.removeFromBottom (small ? 212 : 248);
            area.removeFromBottom (space);
            parts = area;
            auto in = parts.withTrimmedLeft (16).withTrimmedRight (16).withTrimmedTop (2);
            sectionBar.setBounds (in.removeFromTop (small ? 70 : 78));
            if (small) in.removeFromBottom (6);
            else placeTools (in.removeFromBottom (50).withTrimmedRight (8).withTrimmedBottom (12).removeFromBottom (30));
            timeline.setBounds (in.withTrimmedRight (8));
        }
        mixer.setBounds (mix.withTrimmedLeft (10).withTrimmedRight (16).withTrimmedBottom (2));
        boardCards.push_back (parts);
        boardCards.push_back (mix);
    }
    timelineButton.setBounds (timeline.getX(), timeline.getY() + (small ? 2 : 6), TimelineComponent::headerW - 8, 26);
    timelineButton.toFront (false);
    glowImage = {};
}

void MainComponent::resized()
{
    timeline.setFolded (settings.timelineHidden);
    auto r = getLocalBounds();
    voiceBadge.setBounds (getLocalBounds().withSizeKeepingCentre (440, 84));
    if (ui::board()) { resizedBoard(); return; }

    // header buttons, right aligned
    const int bh = 44, by = (headerH - bh) / 2;
    int x = getWidth() - 12;
    auto place = [&] (ui::IconButton& b, int w, int gapAfter)
    {
        x -= w;
        b.setBounds (x, by, w, bh);
        x -= gapAfter;
    };
    // right: key, pad, edit, menu
    place (menuButton, 50, 8);
    if (welcome == nullptr) place (editButton, 66, 8);
    place (padMoreButton, 24, 3);
    place (padButton, 60, 8);
    place (keyButton, 96, 0);
    // the transport in the middle of the window (not over the title, not over the buttons on the right)
    const int transportW = 54 + 8 + 54 + 8 + 86 + 8 + 54;
    const int titleX = SetlistPanel::preferredWidth + gutter + 2; // the title starts where the song's column starts
    const int tx = juce::jlimit (titleX + 180, juce::jmax (titleX + 180, keyButton.getX() - 24 - transportW), getWidth() / 2 - transportW / 2);
    infoArea = { titleX, 10, tx - 16 - titleX, 60 };
    clickFirstButton.setBounds (tx, by, 54, bh);
    rewindButton.setBounds (tx + 62, by, 54, bh);
    playButton.setBounds (tx + 124, by, 86, bh);
    fadeButton.setBounds (tx + 218, by, 54, bh);

    r.removeFromTop (headerH);

    auto footer = r.removeFromBottom (footerH);
    int fx = footer.getRight() - 10;
    auto fplace = [&] (ui::IconButton& b, int w)
    {
        fx -= w;
        b.setBounds (fx, footer.getY() + 2, w, footer.getHeight() - 5);
        fx -= 6;
    };
    const bool hidden = settings.timelineHidden || welcome != nullptr; // no zoom without a timeline
    for (auto* b : { &fitButton, &zoomInButton, &zoomOutButton, &followButton })
        b->setVisible (! hidden);
    if (! hidden)
    {
        fplace (fitButton, 64);
        fplace (zoomInButton, 30);
        fplace (zoomOutButton, 30);
        fplace (followButton, 60);
        fx -= 10;
    }
    fplace (midiMapButton, 50);
    fplace (keyMapButton, 44);
    timelineButton.setIcon (hidden ? ui::IconButton::Icon::TriRight : ui::IconButton::Icon::TriDown);

    setlistPanel.setBounds (r.removeFromLeft (SetlistPanel::preferredWidth));
    timeline.setVisible (welcome == nullptr);
    if (hidden)
    {
        // folded: big blocks to tap, the timeline down to its ruler and arrangement row (where you are in
        // the whole song), and the rest to the mixer (taller faders)
        sectionBar.setBounds (r.removeFromTop (juce::jlimit (SectionBar::preferredHeight, 150, r.getHeight() / 4)).reduced (gutter, 0));
        timeline.setBounds (r.removeFromTop (TimelineComponent::lanesTopFixed()));
        mixer.setBounds (r);
    }
    else
    {
        sectionBar.setBounds (r.removeFromTop (SectionBar::preferredHeight).reduced (gutter, 0));
        mixer.setBounds (r.removeFromBottom (MixerComponent::preferredHeight));
        timeline.setBounds (r);
    }
    // the toggle in the ruler's corner, the same open or folded
    timelineButton.setBounds (timeline.getX() + gutter, timeline.getY(), TimelineComponent::headerW - 2 * gutter, TimelineComponent::rulerH);
    timelineButton.toFront (false);
    if (welcome != nullptr)
        welcome->setBounds (setlistPanel.getRight(), headerH, getWidth() - setlistPanel.getRight(), getHeight() - headerH - footerH);
}

void MainComponent::setTimelineHidden (bool hidden)
{
    settings.timelineHidden = hidden;
    resized();
    timeline.zoomToFit(); // folded: the whole song in the row; open: from the whole song
    repaint();
}

// Equilibrio V2 takes its light from the cover of the song
std::string MainComponent::backdropCover() const
{
    return ui::board() && ui::glass ? engine.getSong().cover : std::string();
}

void MainComponent::paint (juce::Graphics& g)
{
    if (ui::glass)
    {
        // Equilibrio: a warm light from above, a cool one from below left. Drawn once per size, background
        // included, in the pixels of the screen: painting it again is a plain copy
        const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const int pw = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)), ph = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
        if (glowImage.getWidth() != pw || glowImage.getHeight() != ph || glowCover != backdropCover())
        {
            glowImage = juce::Image (juce::Image::RGB, pw, ph, false);
            juce::Graphics gi (glowImage);
            gi.fillAll (ui::col::bg);
            glowCover = backdropCover();
            const auto cover = glowCover.empty() ? juce::Image() : songinfo::cover (library, glowCover);
            const float w = (float) pw, h = (float) ph;
            if (ui::board())
            {
                // two soft ellipses, as in the drawing, then the cards
                auto light = [&] (juce::Colour c, float a, float cx, float cy, float rx, float ry)
                {
                    const juce::Graphics::ScopedSaveState saved (gi);
                    gi.addTransform (juce::AffineTransform::scale (rx, ry).translated (cx, cy));
                    gi.setGradientFill (juce::ColourGradient (c.withAlpha (a), 0.0f, 0.0f, c.withAlpha (0.0f), 1.0f, 0.0f, true));
                    gi.fillEllipse (-1.0f, -1.0f, 2.0f, 2.0f);
                };
                if (cover.isValid()) // the song's own colours
                {
                    gi.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                    gi.drawImage (ui::coverLight (cover, pw, ph, ui::col::bg), { w, h }, juce::RectanglePlacement::stretchToFit);
                }
                else
                {
                    light (ui::glowWarm, 0.34f, w * 0.639f, h * 0.067f, w * 0.278f, h * 0.289f);
                    light (ui::glowCool, 0.32f, w * 0.083f, h * 0.867f, w * 0.264f, h * 0.333f);
                }
                for (const auto& card : boardCards)
                {
                    const auto c = card.toFloat() * scale;
                    gi.setColour (juce::Colours::white.withAlpha (0.05f));
                    gi.fillRoundedRectangle (c, 22.0f * scale);
                    gi.setColour (juce::Colours::white.withAlpha (0.09f));
                    gi.drawRoundedRectangle (c.reduced (0.5f * scale), 21.5f * scale, scale);
                }
            }
            else
            {
            juce::ColourGradient warm (ui::glowWarm.withAlpha (0.20f), w * 0.62f, -h * 0.12f,
                                       ui::glowWarm.withAlpha (0.0f), w * 0.62f + w * 0.42f, -h * 0.12f, true);
            gi.setGradientFill (warm);
            gi.fillAll();
            juce::ColourGradient cool (ui::glowCool.withAlpha (0.15f), w * 0.05f, h * 0.95f,
                                       ui::glowCool.withAlpha (0.0f), w * 0.05f + w * 0.38f, h * 0.95f, true);
            gi.setGradientFill (cool);
            gi.fillAll();
            }
        }
        g.drawImageTransformed (glowImage, juce::AffineTransform::scale (1.0f / scale));
    }
    else
        g.fillAll (ui::col::bg);

    const auto clip = g.getClipBounds();
    if (clip.intersects (headerBounds()))
        paintHeader (g, clip);
    if (clip.intersects (footerBounds()))
        paintFooter (g);
}

juce::String MainComponent::keyNote() const
{
    const auto& song = engine.getSong();
    if (song.activeVersion < 0) return {};
    const auto& v = song.versions[(size_t) song.activeVersion];
    return v.generated ? juce::String (" (trasposta ") + (v.semitones > 0 ? "+" : "") + juce::String (v.semitones) + ")" : juce::String (" (versione)");
}

void MainComponent::paintBoardHeader (juce::Graphics& g, juce::Rectangle<int> clip)
{
    if (currentSongId.isEmpty()) return;
    const auto& song = engine.getSong();
    const bool small = ui::metrics.small;
    const float big = small ? 40.0f : 52.0f;
    if (clip.intersects (boardClock))
    {
        // every figure in a cell of the same width: nothing moves while it runs
        const auto f = ui::px (big, 500);
        const auto text = formatClock (engine.positionSeconds());
        const float cell = juce::GlyphArrangement::getStringWidth (f, "0"), dot = juce::GlyphArrangement::getStringWidth (f, ":") + 1.0f;
        float total = 0.0f;
        for (auto c : text) total += juce::CharacterFunctions::isDigit (c) ? cell : dot;
        float x = (float) boardClock.getRight() - total;
        g.setColour (ui::col::text);
        g.setFont (f);
        for (auto c : text)
        {
            const float w = juce::CharacterFunctions::isDigit (c) ? cell : dot;
            g.drawText (juce::String::charToString (c), juce::Rectangle<float> (x - 4.0f, (float) boardClock.getY(), w + 8.0f, 70.0f), juce::Justification::centred, false);
            x += w;
        }
        const double bar = song.tempo.secondsToBar (engine.positionSeconds());
        const int barInt = (int) std::floor (bar);
        const int beat = (int) std::floor ((bar - barInt) * song.tempo.timeSignature().counts() + 1e-6) + 1;
        g.setColour (ui::col::textDim);
        g.setFont (ui::px (small ? 14.0f : 16.0f, 500));
        g.drawText (juce::String (barInt + 1) + "." + juce::String (beat) + (song.sections.empty() ? juce::String() : "    -" + formatShort (engine.remainingSeconds())),
                    boardClock.withY (boardSub.getY()).withHeight (22), juce::Justification::centredRight, false);
    }
    // under the title: key, tempo and metre (a click opens their menu, an empty song is dragged), tracks
    const auto f = ui::px (small ? 14.0f : 16.0f, 500);
    const auto width = [&f] (const juce::String& t) { return juce::roundToInt (std::ceil (juce::GlyphArrangement::getStringWidth (f, t))) + 2; };
    const auto bpm = song.tempo.initialBpm();
    const auto key = juce::String (song.currentKey()) + (song.currentKey().empty() ? juce::String() : keyNote());
    const auto tempo = (std::abs (bpm - std::round (bpm)) < 0.05 ? juce::String ((int) std::lround (bpm)) : juce::String (bpm, 1)) + " BPM    "
                     + juce::String (song.tempo.timeSignature().numerator) + "/" + juce::String (song.tempo.timeSignature().denominator);
    const auto tracks = song.isEmpty() ? juce::String ("Click e pad") : juce::String (engine.numStems()) + " tracce";
    auto row = boardSub;
    const auto keyR = key.isEmpty() ? juce::Rectangle<int>() : row.removeFromLeft (width (key));
    if (key.isNotEmpty()) row.removeFromLeft (17);
    const auto tempoR = row.removeFromLeft (width (tempo));
    boardBpm = tempoR.expanded (6, 3);
    row.removeFromLeft (17);
    if (clip.intersects (boardSub.expanded (8, 4)))
    {
        if (draggingBpm)
        {
            g.setColour (ui::col::panelHi);
            g.fillRoundedRectangle (boardBpm.toFloat(), 8.0f);
        }
        g.setFont (f);
        g.setColour (song.activeVersion >= 0 ? ui::col::accent : ui::col::textDim);
        g.drawText (key, keyR, juce::Justification::centredLeft, true);
        g.setColour (bpmEditable() ? ui::col::text : ui::col::textDim);
        g.drawText (tempo, tempoR, juce::Justification::centredLeft, true);
        g.setColour (ui::col::textDim);
        g.drawText (tracks, row, juce::Justification::centredLeft, true);
    }
    if (clip.intersects (infoArea))
    {
        g.setColour (ui::col::text);
        const juce::String title (song.title);
        float size = big; // a long title is written smaller, then cut
        while (size > big * 0.55f && juce::GlyphArrangement::getStringWidth (ui::px (size, 700), title) > (float) infoArea.getWidth()) size -= 1.0f;
        g.setFont (ui::px (size, 700));
        g.drawText (title, infoArea, juce::Justification::centredLeft, true);
    }
}

void MainComponent::paintHeader (juce::Graphics& g, juce::Rectangle<int> clip)
{
    if (ui::board()) { paintBoardHeader (g, clip); return; }
    const auto& song = engine.getSong();
    g.setColour (ui::col::panel);
    g.fillRect (headerBounds());

    const auto bpm = song.tempo.initialBpm();
    const juce::String bpmText = std::abs (bpm - std::round (bpm)) < 0.05 ? juce::String ((int) std::lround (bpm))
                                                                         : juce::String (bpm, 1);
    if (currentSongId.isEmpty())
        return; // nothing loaded: nothing to tell
    if (clip.intersects (bpmArea())) // tempo and metre: click for the menu; empty song: drag up / down
    {
        if (draggingBpm)
        {
            g.setColour (ui::col::panelHi);
            g.fillRoundedRectangle (bpmArea().toFloat(), ui::corner (8.0f));
        }
        const auto r = bpmArea().withTrimmedLeft (6);
        g.setColour (ui::col::text);
        g.setFont (ui::font (25.0f, true));
        g.drawText (bpmText, r.getX(), 12, r.getWidth(), 34, juce::Justification::centredLeft, false);
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (13.0f));
        g.drawText (juce::String (song.tempo.timeSignature().numerator) + "/" + juce::String (song.tempo.timeSignature().denominator),
                    r.getX(), 47, r.getWidth(), 18, juce::Justification::centredLeft, false);
        if (bpmEditable())
        {
            g.setColour (ui::col::textFaint);
            const float ax = (float) bpmArea().getRight() - 9.0f;
            juce::Path p;
            p.addTriangle (ax - 3.5f, 27.0f, ax + 3.5f, 27.0f, ax, 22.0f);
            p.addTriangle (ax - 3.5f, 32.0f, ax + 3.5f, 32.0f, ax, 37.0f);
            g.fillPath (p);
        }
    }

    if (clip.intersects (clockArea()))
    {
        const double t = engine.positionSeconds();
        const double bar = song.tempo.secondsToBar (t);
        const int barInt = (int) std::floor (bar);
        const int beat = (int) std::floor ((bar - barInt) * song.tempo.timeSignature().counts() + 1e-6) + 1;
        const auto r = clockArea();
        g.setColour (ui::col::text);
        g.setFont (ui::mono (28.0f));
        g.drawText (formatClock (t), r.getX(), 12, r.getWidth(), 34, juce::Justification::centredLeft, false);
        g.setColour (ui::col::textDim);
        g.setFont (ui::mono (11.5f));
        g.drawText (juce::String (barInt + 1) + "." + juce::String (beat)
                        + (song.sections.empty() ? juce::String() : "   -" + formatShort (engine.remainingSeconds())),
                    r.getX(), 48, r.getWidth(), 16, juce::Justification::centredLeft, false);
    }

    if (clip.intersects (infoArea))
    {
        g.setColour (ui::col::text);
        g.setFont (ui::font (21.0f, true));
        g.drawText (juce::String (song.title), infoArea.withHeight (36), juce::Justification::centredLeft, true);

        juce::String sub;
        if (! song.currentKey().empty())
        {
            sub << juce::String (song.currentKey());
            if (song.activeVersion >= 0)
            {
                const auto& v = song.versions[(size_t) song.activeVersion];
                sub << (v.generated ? juce::String (" (trasposta ") + (v.semitones > 0 ? "+" : "") + juce::String (v.semitones) + ")"
                                    : juce::String (" (versione)"));
            }
            sub << "   ";
        }
        sub << (song.isEmpty() ? juce::String ("Click e pad") : juce::String (engine.numStems()) + " tracce");
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (12.5f));
        g.drawText (sub, infoArea.withTrimmedTop (36).withHeight (18), juce::Justification::centredLeft, true);
    }
}

void MainComponent::paintFooter (juce::Graphics& g)
{
    // footer
    const auto fb = footerBounds();
    if (! ui::board())
    {
        g.setColour (ui::col::panel);
        g.fillRect (fb);
    }
    g.setColour (ui::col::textFaint);
    g.setFont (ui::font (11.0f));
    auto status = engine.statusMessage();
    if (transposer != nullptr)
        status = transposeLabel + ": " + juce::String (juce::roundToInt (transposer->progress() * 100.0f)) + "%";
    else if (analyzer != nullptr)
    {
        const auto* ls = library.findSong (analyzer->songId());
        status = "Analisi " + (ls != nullptr ? juce::String (ls->song.title) : juce::String()) + ": " + analyzer->stage() + "  "
               + juce::String (juce::roundToInt (analyzer->progress() * 100.0f)) + "%";
    }
    else if (modelDownload != nullptr)
        status = "Download del modello per la guida...";
    else if (status.isEmpty())
        status = transientStatus;
    // messages first and readable; the card's name is only a reminder
    const auto device = engine.deviceDescription();
    auto area = fb.withTrimmedLeft (18).withTrimmedRight (settings.timelineHidden ? 20 : 250);
    if (ui::board())
    {
        auto line = boardStatus;
        if (status.isNotEmpty())
        {
            const auto f = ui::px (12.0f, 600);
            g.setFont (f);
            g.setColour (ui::col::text);
            const int w = juce::jmin (line.getWidth(), juce::GlyphArrangement::getStringWidthInt (f, status) + 24);
            g.drawText (status, line.removeFromLeft (w), juce::Justification::centredLeft, true);
        }
        g.setFont (ui::px (11.0f, 500));
        g.setColour (ui::col::textDim);
        g.drawText (device, line, juce::Justification::centredLeft, true);
        return;
    }
    if (status.isNotEmpty())
    {
        const auto f = ui::font (12.0f, true);
        g.setFont (f);
        g.setColour (ui::col::text);
        const int w = juce::jmin (area.getWidth(), juce::GlyphArrangement::getStringWidthInt (f, status) + 24);
        g.drawText (status, area.removeFromLeft (w), juce::Justification::centredLeft, true);
        g.setFont (ui::font (11.0f));
        g.setColour (ui::col::textFaint);
    }
    g.drawText (device, area, juce::Justification::centredLeft, true);
}

void MainComponent::setEmptySongBpm (double bpm, bool settle)
{
    bpm = juce::jlimit (30.0, 300.0, bpm);
    if (engine.setSongBpm (bpm, settle) || settle)
    {
        sectionBar.songChanged();
        timeline.repaint();
        mixer.repaint();
        repaint (headerBounds());
    }
    if (settle)
    {
        settings.lastBpm = bpm;
        syncCurrentSong();
    }
}

void MainComponent::mouseMove (const juce::MouseEvent& e)
{
    const bool over = bpmArea().contains (e.getPosition()) && engine.getSong().sections.size() > 0;
    setMouseCursor (! over ? (infoArea.contains (e.getPosition()) && currentSongId.isNotEmpty() ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor)
                           : bpmEditable() ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::PointingHandCursor);
}

namespace
{
const pbc::TimeSignature meterChoices[] = { { 4, 4 }, { 3, 4 }, { 6, 8 }, { 6, 8, true }, { 2, 4 }, { 5, 4 }, { 7, 8 }, { 12, 8 }, { 12, 8, true } };
juce::String meterName (const pbc::TimeSignature& t)
{
    return juce::String (t.numerator) + "/" + juce::String (t.denominator)
         + (t.compound() ? " in " + juce::String (t.counts()) : juce::String()); // how many clicks in a bar
}
juce::StringArray meterNames (const juce::String& first) // for a list; first: an entry before them
{
    juce::StringArray a;
    if (first.isNotEmpty()) a.add (first);
    for (const auto& c : meterChoices) a.add (meterName (c));
    return a;
}
std::optional<pbc::TimeSignature> meterAt (int i)
{
    return i >= 0 && i < (int) std::size (meterChoices) ? std::optional<pbc::TimeSignature> (meterChoices[i]) : std::nullopt;
}
} // namespace

void MainComponent::askBpm()
{
    auto* w = new ui::Dialog ("Tempo", {}, this);
    w->addTextEditor ("bpm", juce::String (engine.getSong().tempo.initialBpm(), 2).trimCharactersAtEnd ("0").trimCharactersAtEnd ("."), "BPM");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    const auto id = currentSongId;
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, id] (int r)
    {
        const double v = w->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue();
        if (safe == nullptr || r != 1 || v <= 0.0 || safe->currentSongId != id) return;
        safe->applyTempo (juce::jlimit (30.0, 300.0, v), safe->engine.getSong().tempo.firstBarSeconds());
        safe->syncCurrentSong();
    }), true);
}

// ---------------------------------------------------------------------------------------------
// Voice commands
// ---------------------------------------------------------------------------------------------

juce::File MainComponent::voiceTakesFolder() { return Library::appDataFolder().getChildFile ("Voce"); }

void MainComponent::applyVoice()
{
    voice.reset();
    voiceError.clear();
    voiceKeyDown = false;
    voiceBadge.setVisible (false);
    if (! settings.voiceOn) return;

    voice = std::make_unique<VoiceInput> (GuideAnalyzer::defaultModelFile(), settings.voiceSave ? voiceTakesFolder() : juce::File());
    voice->setPedal (settings.voicePedal);
    voice->onPedal = [this] (bool down) { voiceButton (down); };
    voice->onPedalLearned = [this] (juce::String p) { settings.voicePedal = p; saveAppSettings(); };
    voice->onAnswer = [this] (VoiceInput::Answer a) { onVoice (a); };
    double rate = 48000.0;
    int buffer = 512;
    if (auto* d = deviceManager.getCurrentAudioDevice()) { rate = d->getCurrentSampleRate(); buffer = d->getCurrentBufferSizeSamples(); }
    voiceError = voice->open (settings.voiceMic, settings.voiceChannel, rate, buffer);
}

void MainComponent::voiceButton (bool down)
{
    if (voice == nullptr) return;
    wake();
    if (down)
    {
        voice->press();
        voiceBadge.show ("Ti ascolto", ui::col::accent);
        voiceBadgeUntil = juce::Time::getMillisecondCounter() + 60000;
        return;
    }
    if (! voice->held()) return;
    voiceWords = pbc::voiceVocabulary (engine.getSong());
    voice->release (voiceWords);
    if (voice->thinking()) voiceBadge.show ("...", ui::col::textDim);
    voiceBadgeUntil = juce::Time::getMillisecondCounter() + (voice->thinking() ? 8000 : 0);
}

void MainComponent::updateVoice()
{
    if (voice == nullptr) return;
    if (voiceKeyDown && ! juce::KeyPress::isKeyCurrentlyDown ('V') && ! juce::KeyPress::isKeyCurrentlyDown ('v'))
    {
        voiceKeyDown = false;
        voiceButton (false);
    }
    if (voiceBadge.isVisible() && juce::Time::getMillisecondCounter() > voiceBadgeUntil)
        voiceBadge.setVisible (false);
}

void MainComponent::onVoice (const VoiceInput::Answer& a)
{
    juce::String said = "Non capito";
    bool done = false;
    if (! voice->modelLoaded()) said = "Manca il modello (Impostazioni, Voce)";
    if (a.command >= 0 && a.command < (int) voiceWords.size())
    {
        using Action = pbc::VoiceCommand::Action;
        const auto& c = voiceWords[(size_t) a.command];
        const bool playing = engine.isPlaying();
        said = juce::String (c.phrases[0]);
        said = said.substring (0, 1).toUpperCase() + said.substring (1);
        switch (c.action)
        {
            case Action::GoToPart:
            {
                const int k = pbc::resolveVoiceBlock (engine.getSong(), engine.playBlocks(), engine.currentBlock(), c);
                if (k < 0) break;
                if (playing) engine.requestBlockJump (k); else engine.locateBlock (k);
                done = true;
                break;
            }
            case Action::Repeat:
                if (! engine.isBlockLooped (engine.currentBlock())) engine.toggleBlockLoop (engine.currentBlock());
                done = true;
                break;
            case Action::FadeOut:  if (playing && ! engine.isSequenceFaded()) { engine.fadeOutSequence (4.0); done = true; } break;
            case Action::FadeIn:   if (engine.isSequenceFaded()) { engine.fadeInSequence(); done = true; } break;
            case Action::Stop:     if (playing || deckAudible()) { togglePlay(); done = true; } break;
            case Action::Play:     if (! playing && ! deckAudible()) { togglePlay(); done = true; } break;
            case Action::NextSong: queueRelative (+1); done = true; break;
        }
        if (! done) said << "  (niente da fare)";
    }
    logDiagnosis ("voce: \"" + juce::String::fromUTF8 (a.heard.c_str()).trim() + "\" -> " + said + " (" + juce::String (a.below, 1) + ", " + juce::String (a.margin, 1) + ")");
    voiceBadge.show (said, done ? ui::col::accent : ui::col::warn);
    voiceBadgeUntil = juce::Time::getMillisecondCounter() + 2500;
}

void MainComponent::VoiceBadge::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (ui::solid (ui::col::panelHi));
    g.fillRoundedRectangle (r, 16.0f);
    g.setColour (colour);
    g.drawRoundedRectangle (r, 16.0f, 2.0f);
    g.setFont (ui::font (27.0f, true));
    g.drawFittedText (text, getLocalBounds().reduced (18, 6), juce::Justification::centred, 1, 0.6f);
}

// ---------------------------------------------------------------------------------------------
// Tap the ONE: the grid of a multitrack without a click
// ---------------------------------------------------------------------------------------------

void MainComponent::scanRhythm()
{
    if (currentSongId.isEmpty() || engine.getSong().isEmpty() || songHits.count (currentSongId) > 0
        || (rhythmScan != nullptr && rhythmScan->songId() == currentSongId && rhythmScan->isThreadRunning()))
        return;
    juce::Component::SafePointer<MainComponent> safe (this);
    rhythmScan = std::make_unique<RhythmScan> (currentSongId, engine.getSong(), [safe] (juce::String id, std::vector<pbc::Hit> hits)
    {
        juce::MessageManager::callAsync ([safe, id, hits = std::move (hits)]() mutable
        {
            if (safe == nullptr) return;
            safe->songHits[id] = std::move (hits);
            safe->giveHitsToTimeline();
        });
    });
    rhythmScan->startThread (juce::Thread::Priority::low);
}

void MainComponent::giveHitsToTimeline()
{
    std::vector<double> at;
    if (const auto it = songHits.find (currentSongId); it != songHits.end())
        for (const auto& h : it->second) at.push_back (h.time);
    timeline.setClickOnsets (std::move (at));
}

void MainComponent::tapOne()
{
    if (engine.getSong().isEmpty()) return;
    if (! engine.isPlaying())
    {
        transientStatus = "Premi Play, poi batti l'uno";
        return;
    }
    double t = engine.positionSecondsSmooth();
    if (auto* dev = deviceManager.getCurrentAudioDevice()) // what is heard now left a little earlier
        t -= dev->getOutputLatencyInSamples() / juce::jmax (8000.0, dev->getCurrentSampleRate());
    if (! taps.empty() && t <= taps.back() + 0.1) taps.clear(); // a jump backwards: from the start
    taps.push_back (t);
    lastTapMs = juce::Time::getMillisecondCounter();
    engine.setClickHeld (true);
    transientStatus = "Uno: " + juce::String ((int) taps.size()) + (taps.size() < 4 ? "  (almeno 4)" : "  (poi aspetta)");
}

void MainComponent::updateTaps()
{
    if (taps.empty()) return;
    const double gap = taps.size() > 1 ? (taps.back() - taps.front()) / (double) (taps.size() - 1) : 2.5;
    const double waited = (juce::Time::getMillisecondCounter() - lastTapMs) / 1000.0;
    if (engine.isPlaying() && waited < juce::jlimit (2.0, 8.0, gap * 1.6)) return;

    const auto done = std::move (taps);
    taps.clear();
    engine.setClickHeld (false);
    if (done.size() < 4) { transientStatus = "Servono almeno 4 battute"; return; }
    static const std::vector<pbc::Hit> none;
    const auto it = songHits.find (currentSongId);
    auto& song = engine.songForEditing();
    const auto g = pbc::fitTaps (done, song.tempo.timeSignature(), it != songHits.end() ? it->second : none, song.lengthSeconds);
    if (! g.ok) { transientStatus = "Non regolare: batti solo l'uno di ogni battuta"; return; }

    // the same bar 1, on the nearest new bar line (not before the song starts)
    pbc::TempoMap now (g.bpm, song.tempo.timeSignature(), g.downbeat);
    const double bar = now.barToSeconds (1.0) - now.barToSeconds (0.0);
    double first = g.downbeat + std::round ((song.tempo.firstBarSeconds() - g.downbeat) / bar) * bar;
    while (first < -0.03) first += bar;
    now.setFirstBarSeconds (first);
    song.regrid (now);
    song.fitSectionsToAudio();
    song.userEditedStructure = true;
    engine.notifyStructureChanged();
    timeline.songChanged();
    sectionBar.songChanged();
    timeline.setGridLocked (false); // the arrows are the next thing to use
    transientStatus = "Griglia: " + juce::String (g.bpm, std::abs (g.bpm - std::round (g.bpm)) < 0.005 ? 0 : 1) + " BPM"
                    + (g.refined ? juce::String() : juce::String ("  (ritocca con le frecce)"));
    syncCurrentSong();
    repaint();
}

void MainComponent::showTempoMenu()
{
    const auto& song = engine.getSong();
    const double bpm = song.tempo.initialBpm();
    auto fmt = [] (double v) { return juce::String (v, std::abs (v - std::round (v)) < 0.05 ? 0 : 1); };
    juce::PopupMenu m;
    m.addSectionHeader (fmt (bpm) + " BPM");
    const bool stopped = ! engine.isPlaying();
    m.addItem (1, "Dimezza (" + fmt (bpm / 2.0) + ")", stopped && bpm / 2.0 >= 30.0);
    m.addItem (2, "Raddoppia (" + fmt (bpm * 2.0) + ")", stopped && bpm * 2.0 <= 300.0);
    const auto ts = song.tempo.timeSignature();
    if (ts.compound()) // the number on the chart counts dotted quarters: the same number, another tempo
        m.addItem (4, fmt (bpm) + " alla puntata (" + fmt (bpm * 1.5) + ")", stopped && bpm * 1.5 <= 300.0);
    if (! song.isEmpty())
        m.addItem (5, "Scrivi BPM...", stopped);
    juce::PopupMenu meter;
    for (int i = 0; i < (int) std::size (meterChoices); ++i)
    {
        const auto& c = meterChoices[i];
        meter.addItem (10 + i, meterName (c), stopped, ts.numerator == c.numerator && ts.denominator == c.denominator && ts.slow == c.slow);
    }
    m.addSubMenu ("Metrica (" + meterName (ts) + ")", meter, stopped);
    if (! stopped)
        m.addItem (3, "Ferma per cambiare", false);
    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (bpmArea())),
                     [safe] (int r)
    {
        if (safe == nullptr || r < 1 || r == 3 || safe->engine.isPlaying())
            return;
        if (r == 5) { safe->askBpm(); return; }
        auto& s = safe->engine.songForEditing();
        if (r == 1) s.halveTempo();
        else if (r == 2) s.doubleTempo();
        else if (r == 4)
        {
            auto t = s.tempo;
            t.setInitialBpm (t.initialBpm() * 1.5);
            s.regrid (t);
            s.fitSectionsToAudio();
        }
        else if (r >= 10 && r < 10 + (int) std::size (meterChoices))
        {
            const auto& c = meterChoices[r - 10];
            s.setMeter (c.numerator, c.denominator, c.slow);
            s.fitSectionsToAudio();
        }
        else return;
        s.userEditedStructure = true;
        safe->engine.notifyStructureChanged();
        safe->timeline.songChanged();
        safe->sectionBar.songChanged();
        safe->syncCurrentSong();
        safe->repaint();
    });
}

void MainComponent::mouseDown (const juce::MouseEvent& e)
{
    if (infoArea.contains (e.getPosition()) && currentSongId.isNotEmpty())
    {
        showSongWindow (*this);
        return;
    }
    if (engine.getSong().sections.size() > 0 && bpmArea().contains (e.getPosition())
        && (! bpmEditable() || e.mods.isPopupMenu()))
    {
        showTempoMenu(); // multitracks: the grid at half / double tempo (a click in eighths, ...)
        return;
    }
    draggingBpm = bpmEditable() && bpmArea().contains (e.getPosition());
    bpmDragStart = bpmDragValue = engine.getSong().tempo.initialBpm();
    if (draggingBpm) repaint (bpmArea());
}

void MainComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (! draggingBpm) return;
    // 1 BPM every 4 pixels (shift: 0.1 BPM, for a precise value)
    const bool fine = e.mods.isShiftDown();
    const double v = bpmDragStart - e.getDistanceFromDragStartY() * (fine ? 0.025 : 0.25);
    bpmDragValue = fine ? std::round (v * 10.0) / 10.0 : std::round (v);
    setEmptySongBpm (bpmDragValue, false);
}

void MainComponent::mouseUp (const juce::MouseEvent&)
{
    if (! draggingBpm) return;
    draggingBpm = false;
    setEmptySongBpm (engine.getSong().tempo.initialBpm(), true); // loops stretched to the new tempo, song saved
}

void MainComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! bpmEditable() || ! bpmArea().contains (e.getPosition())) return;
    auto* w = new ui::Dialog ("Tempo", {}, this);
    w->addTextEditor ("bpm", juce::String (engine.getSong().tempo.initialBpm(), 1).replace (".0", ""), "BPM");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
    {
        const double v = w->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue();
        if (safe != nullptr && r == 1 && v > 0.0)
            safe->setEmptySongBpm (v, true);
    }), true);
}

bool MainComponent::keyPressed (const juce::KeyPress& k)
{
    if (mapKey (k)) return true; // first the keys given by hand
    if (onFullScreen != nullptr
        && (k.getKeyCode() == juce::KeyPress::F11Key || (coveringScreen && k == juce::KeyPress::escapeKey)
            || ((k.getKeyCode() == 'F' || k.getKeyCode() == 'f') && k.getModifiers().isCommandDown() && k.getModifiers().isCtrlDown())))
    {
        onFullScreen();
        return true;
    }
    if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
    {
        if (k.getModifiers().isShiftDown()) redo(); else undo();
        return true;
    }
    if (k.getModifiers().isCommandDown() && (k.getKeyCode() == 'Y' || k.getKeyCode() == 'y'))
    {
        redo();
        return true;
    }
    if (timeline.isEditMode() && (k.getKeyCode() == juce::KeyPress::deleteKey || k.getKeyCode() == juce::KeyPress::backspaceKey))
        return timeline.deleteSelectedSection();

    if (k.getModifiers().isCommandDown())
    {
        const auto c = k.getTextCharacter();
        const int code = k.getKeyCode();
        const bool in = c == '+' || c == '=' || code == '+' || code == '=', out = c == '-' || code == '-', reset = code == '0';
        if (in || out || reset)
        {
            const int i = zoomSteps().indexOf (settings.zoom), next = reset ? 100 : zoomSteps()[juce::jlimit (0, zoomSteps().size() - 1, i + (in ? 1 : -1))];
            if (zoomFits (next)) { setZoom (next); saveAppSettings(); }
            return true;
        }
    }
    if (k.getModifiers().isCommandDown() && ! k.getModifiers().isShiftDown() && (k.getKeyCode() == 'K' || k.getKeyCode() == 'k' || k.getKeyCode() == 'M' || k.getKeyCode() == 'm'))
    {
        setMapMode (k.getKeyCode() == 'K' || k.getKeyCode() == 'k' ? MapMode::Key : MapMode::Midi);
        return true;
    }
    if (k == juce::KeyPress (',', juce::ModifierKeys::commandModifier, 0))
    {
        showSettingsWindow (*this);
        return true;
    }
    if (k == juce::KeyPress::spaceKey)
    {
        togglePlay();
        return true;
    }
    if (k == juce::KeyPress::tabKey && dynamic_cast<juce::TextEditor*> (getCurrentlyFocusedComponent()) == nullptr)
    {
        if (timelineButton.isVisible()) timelineButton.onClick(); // opens and folds the timeline
        return true;                                              // (never a walk from button to button)
    }
    if (k == juce::KeyPress::homeKey)
    {
        engine.stop();
        return true;
    }

    if (k.getKeyCode() == juce::KeyPress::pageDownKey) { queueRelative (+1); return true; }
    if (k.getKeyCode() == juce::KeyPress::pageUpKey)   { queueRelative (-1); return true; }
    if (timeline.isEditMode() && (k.getKeyCode() == juce::KeyPress::leftKey || k.getKeyCode() == juce::KeyPress::rightKey))
    {
        // nudge the grid: 10 ms, 1 ms with shift
        const double step = k.getModifiers().isShiftDown() ? 0.001 : 0.010;
        if (! timeline.nudgeGrid (k.getKeyCode() == juce::KeyPress::rightKey ? step : -step))
            transientStatus = "Griglia bloccata: apri il lucchetto in alto a destra";
        return true;
    }

    const auto c = k.getTextCharacter();
    if ((c == 'l' || c == 'L') && ! k.getModifiers().isCommandDown())
    {
        engine.toggleBlockLoop (engine.currentBlock()); // loop on/off for the block being played
        return true;
    }
    if (voice != nullptr && (c == 'v' || c == 'V') && ! k.getModifiers().isCommandDown())
    {
        if (! voiceKeyDown) { voiceKeyDown = true; voiceButton (true); } // (the key repeats while it is held)
        return true;
    }
    if (timeline.isEditMode() && (c == 't' || c == 'T') && ! k.getModifiers().isCommandDown())
    {
        tapOne();
        return true;
    }
    if (timeline.isEditMode() && (c == 'p' || c == 'P') && ! k.getModifiers().isCommandDown())
    {
        timeline.addPartAtPlayhead();
        return true;
    }
    if (c >= '1' && c <= '9' && ! k.getModifiers().isAnyModifierKeyDown())
    {
        const int index = (int) (c - '1'); // block of the arrangement
        if ((size_t) index < engine.playBlocks().size())
        {
            if (engine.isPlaying())
                engine.requestBlockJump (index);
            else
                engine.locateBlock (index);
        }
        return true;
    }
    return false;
}

void MainComponent::togglePlay()
{
    if (deckAudible()) // the next song already sounding (transition): stop everything
    {
        retireDeck();
        if (engine.isPlaying())
            engine.pause();
        return;
    }
    if (engine.isPlaying() || engine.isStarting())
        engine.pause();
    else if (opening != nullptr) // the song chosen last is still opening: it starts as soon as it can (again: no)
        playWhenOpen = ! playWhenOpen;
    else if (engine.isClickFirst())
    {
        if (engine.clickFirstArmed())
            engine.disarmClickFirstStart(); // Play again: not yet (the click goes on)
        else
            engine.armClickFirstStart(); // on the next downbeat
    }
    else
    {
       #if PBC_FREE_PITCH
        if (! mayPlay()) return;
       #endif
        engine.play();
    }
    wake();
    // the followers of the MIDI clock hear about it as soon as the first block is out, not at the next tick
    if (auto* dev = deviceManager.getCurrentAudioDevice())
    {
        juce::Component::SafePointer<MainComponent> safe (this);
        juce::Timer::callAfterDelay (3 + juce::roundToInt (1000.0 * dev->getCurrentBufferSizeSamples() / juce::jmax (8000.0, dev->getCurrentSampleRate())),
                                     [safe] { if (safe != nullptr) safe->updateMidiClock(); });
    }
}

bool MainComponent::tickClock()
{
    // the bar and the beat under it move on their own time
    const auto& tempo = engine.getSong().tempo;
    const double t = engine.positionSeconds();
    const auto clock = formatClock (t) + "|" + juce::String ((juce::int64) std::floor (tempo.secondsToBar (t) * tempo.timeSignature().counts() + 1e-6)) + "|" + formatShort (engine.remainingSeconds());
    if (clock == lastClockKey)
        return false;
    lastClockKey = clock;
    repaint (clockArea());
    return true;
}

// Called at every refresh of the screen. macOS (and some Windows drivers) redraw the smallest rectangle around
// everything that changed in a frame: the clock at the top left and a meter at the bottom right would mean the
// whole window, sixty times a second. So each frame draws one area only, in turns: the playhead, the blocks,
// the clock, the meters. None of them changes at every frame, so each keeps its own pace.
void MainComponent::drawFrame()
{
    ++frameCount;
    if (slowTimer && frameCount % 6 != 0)
        return; // nothing moves
    for (int i = 0; i < 4; ++i)
    {
        const int area = (nextArea + i) % 4;
        bool drawn = false;
        if (area == 0) drawn = timeline.isVisible() && timeline.tick();
        if (area == 1) drawn = sectionBar.isVisible() && sectionBar.tick();
        if (area == 2) drawn = tickClock();
        if (area == 3)
            if (const double now = juce::Time::getMillisecondCounterHiRes(); now - lastMeterMs > 30.0)
            {
                lastMeterMs = now;
                drawn = mixer.tick();
            }
        if (drawn)
        {
            nextArea = (area + 1) % 4;
            return;
        }
    }
}

void MainComponent::wake()
{
    lastBusyMs = juce::Time::getMillisecondCounter();
    if (slowTimer)
    {
        slowTimer = false;
        startTimerHz (30);
    }
}

void MainComponent::updateMidiClock()
{
    // the tempo of what is sounding (the next song once it has started on the second engine)
    const AudioEngine& src = (nextDeck != nullptr && nextDeck->isPlaying()) ? *nextDeck : engine;
    const auto& tm = src.getSong().tempo;
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    const bool sounding = engine.isPlaying() || deckAudible();
    if (! sounding && engine.isClickFirst()) // the click alone: MainStage follows it already
        midiClock.update (engine.clickFirstBpm(), true, engine.clickFirstBeat(), nowMs);
    else
    {
        const double beat = tm.secondsToBeat (src.positionSecondsSmooth());
        midiClock.update (sounding ? tm.bpmAtBeat (juce::jmax (0.0, beat)) : tm.initialBpm(), sounding, juce::jmax (0.0, beat), nowMs);
    }
    // the clock goes out when the audio is heard: our buffer later, minus the buffer of the app that follows it
    if (auto* dev = deviceManager.getCurrentAudioDevice())
        midiClock.setDelayMs ((dev->getCurrentBufferSizeSamples() - settings.midiClockReceiverBuffer) * 1000.0
                                  / juce::jmax (8000.0, dev->getCurrentSampleRate())
                              + settings.midiClockOffsetMs);
}

void MainComponent::timerCallback()
{
    engine.housekeeping();
    if (engine.installReadyPad())
        padButton.setOn (engine.isPadPlaying());
    if (engine.takeRateChanged()) // e.g. MainStage switched the card from 48 to 44.1 kHz
    {
        if (nextDeck != nullptr) retireDeck();
        const bool wasPlaying = engine.isPlaying();
        if (wasPlaying) engine.stop();
        if (engine.guideKitFolder().isDirectory()) engine.loadGuideKit (engine.guideKitFolder());
        if (voice != nullptr) applyVoice();
        reloadCurrentSong ("Frequenza della scheda cambiata: " + juce::String (engine.getSampleRate() / 1000.0, 1) + " kHz");
    }
    updateTransitions();
    {
        // while playing: no display / system sleep (and the app is not napped)
        const bool awake = engine.isPlaying() || deckAudible();
        if (awake != keptAwake)
        {
            keptAwake = awake;
            juce::Desktop::setScreenSaverEnabled (! awake);
        }
    }
    if (isShowing() && glowImage.isValid() && glowCover != backdropCover()) repaint(); // another song, another light
    updateMidiClock();
    if (heldKey != 0 && ! juce::KeyPress::isKeyCurrentlyDown (heldKey)) heldKey = 0;
    if (mapMode != MapMode::Off) refreshMapMode();
    updateTaps();
    updateVoice();
    if (! engine.isPlaying() && ! deckAudible()) sidecars.tick();

    if (! engine.isPlaying() && ! deckAudible())
    {
        if (opening != nullptr && opening->done.wait (0))
            loadSongById (juce::String (opening->id));
        else if (opening != nullptr && opening->waited && juce::Time::getMillisecondCounter() - opening->since > 250) // worth a word
            if (const auto* ls = library.findSong (opening->id); ls != nullptr) transientStatus = "Apro " + juce::String (ls->song.title) + "...";
        if (queuedSongId.isNotEmpty())
        {
            const auto q = queuedSongId;
            queuedSongId.clear();
            loadSongById (q);
        }
        if (pendingAnalysis != nullptr)
        {
            auto r = std::move (pendingAnalysis);
            onAnalysisDone (std::move (*r));
        }
        if (analyzer == nullptr && ! analysisQueue.isEmpty()) // analyses put off while playing
        {
            const auto next = analysisQueue[0];
            analysisQueue.remove (0);
            startAnalysis (next);
        }
    }
    const auto now = juce::Time::getMillisecondCounter();
    // comparing the whole song costs: often while hands are on it, once a second when nobody touches anything
    const int hands = juce::Desktop::getInstance().getMouseButtonClickCounter() + juce::Desktop::getInstance().getMouseWheelMoveCounter();
    if (now - lastUndoMs >= (changing || hands != lastHands ? 190u : 1000u))
    {
        lastHands = hands;
        lastUndoMs = now;
        trackUndo();
    }
    if (! engine.isPlaying() && pendingKeyVersion != -2)
    {
        const int v = pendingKeyVersion;
        pendingKeyVersion = -2;
        selectKeyVersion (v);
    }
    if (transposer == nullptr && ! transposeQueue.empty())
    {
        const auto w = transposeQueue.front();
        transposeQueue.erase (transposeQueue.begin());
        transpose (w.songId, w.semitones, w.use);
    }
    setlistPanel.setPreparing (transposer != nullptr ? transposeSongId : juce::String(), transposer != nullptr ? juce::roundToInt (transposer->progress() * 100.0f) : 0);
    const bool sounding = engine.isPlaying() || deckAudible();
    updateKeyButton();
    fadeButton.setOn (engine.isSequenceFaded());
    if (engine.generatedGuideActive() != lastGuideStrip) // arrangement on/off: the generated guide strip comes and goes
    {
        lastGuideStrip = engine.generatedGuideActive();
        mixer.rebuild();
    }
    if (now - lastSaveMs >= 1000) // once a second: save what changed (title, mixer, structure...)
    {
        lastSaveMs = now;
        logAudioHealth();
        updateCopies();
        if (! sounding) updateWelcome();
        syncCurrentSong();
        saveAppSettings();
    }
    setlistPanel.setCurrent (currentSongId, opening != nullptr ? opening->id : queuedSongId);
    const bool waiting = engine.isStarting() || (opening != nullptr && playWhenOpen); // Play pressed, the disk is not ready
    playButton.setIcon (sounding || waiting ? ui::IconButton::Icon::Pause : ui::IconButton::Icon::Play);
    {
        // click first: its button pulses on the beat; Play blinks while it waits for the downbeat
        const bool cf = engine.isClickFirst();
        const double ph = cf ? engine.clickFirstBeat() / engine.getSong().tempo.timeSignature().countLength() : 0.0; // in 6/8 the eighths
        const bool onBeat = cf && ph - std::floor (ph) < 0.2;
        clickFirstButton.setOn (cf);
        clickFirstButton.setOnColour (onBeat ? ui::col::accent.brighter (0.6f) : ui::col::accent);
        playButton.setOn (sounding || (waiting && now % 500 < 250) || (cf && engine.clickFirstArmed() && onBeat));
    }

    // the header only when it changes (the clock: see drawFrame)
    const auto& song = engine.getSong();
    const juce::String key = juce::String (song.title) + "|" + juce::String (song.currentKey()) + "|" + juce::String (song.tempo.initialBpm(), 2)
                           + "|" + juce::String (song.activeVersion) + "|" + juce::String (engine.numStems())
                           + "|" + juce::String (song.tempo.timeSignature().numerator) + "/" + juce::String (song.tempo.timeSignature().denominator);
    if (key != lastHeaderKey)
    {
        lastHeaderKey = key;
        repaint (headerBounds());
    }

    const juce::String footerKey = engine.statusMessage() + engine.deviceDescription() + transientStatus
        + (transposer != nullptr ? juce::String (juce::roundToInt (transposer->progress() * 100.0f)) : juce::String())
        + (analyzer != nullptr ? analyzer->stage() + juce::String (juce::roundToInt (analyzer->progress() * 100.0f)) : juce::String())
        + (modelDownload != nullptr ? "dl" : "");
    if (footerKey != lastFooterKey)
    {
        lastFooterKey = footerKey;
        repaint (footerBounds());
    }

    // nothing sounds and nothing moves: a slower timer (the click, the band and the screen don't need more)
    if (sounding || opening != nullptr || engine.isStarting() || engine.isClickFirst() || engine.isPadPlaying() || transposer != nullptr || analyzer != nullptr || draggingBpm || mixer.moving())
        lastBusyMs = now;
    if (const bool slow = now - lastBusyMs > 1500; slow != slowTimer)
    {
        slowTimer = slow;
        startTimerHz (slow ? 10 : 30);
    }

    // keep the keyboard shortcuts working unless a dialog / text field has the focus
    if (juce::Component::getCurrentlyModalComponent() == nullptr && ! hasKeyboardFocus (true))
        if (auto* peer = getPeer())
            if (peer->isFocused())
                grabKeyboardFocus();
}

// ---------------------------------------------------------------------------------------------
// Menu and dialogs
// ---------------------------------------------------------------------------------------------

void MainComponent::showMenu()
{
    // short on purpose: what is about this song in its window, what is technical in the settings
    const bool hasSong = currentSongId.isNotEmpty();
    juce::PopupMenu m; // (the shortcuts are in the Mac's own menus)
    m.addItem (1, "Nuova canzone dalle tracce...");
    m.addItem (2, "Nuova canzone solo click e pad...");
    if (canAddTracks()) m.addItem (5, "Aggiungi tracce...");
    m.addSeparator();
    const bool canUndo = ! undoStack.empty() || changing, canRedo = ! redoStack.empty();
    if (canUndo) m.addItem (30, "Annulla");
    if (canRedo) m.addItem (31, "Ripeti");
    if (canUndo || canRedo) m.addSeparator();
    if (hasSong) m.addItem (3, "Questa canzone...");
    if (hasSong && countMissingFiles (engine.getSong()) > 0) m.addItem (51, "Ricollega i file mancanti...");
    if (! coveringScreen && isScreenFilled != nullptr) m.addItem (53, isScreenFilled() ? "Finestra piccola" : "Finestra grande");
    if (onFullScreen != nullptr) m.addItem (52, coveringScreen ? "Esci da tutto schermo" : "Tutto schermo");
    m.addItem (4, "Impostazioni...");

    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (menuButton), [safe] (int r)
    {
        if (safe == nullptr) return;
        auto& self = *safe;
        switch (r)
        {
            case 1: self.chooseFiles(); break;
            case 2: self.askEmptySong(); break;
            case 3: showSongWindow (self); break;
            case 4: showSettingsWindow (self); break;
            case 5: if (self.canAddTracks()) self.chooseTracksToAdd(); break;
            case 30: self.undo(); break;
            case 31: self.redo(); break;
            case 51: self.chooseRelinkFolder(); break;
            case 53: if (self.onFillScreen) self.onFillScreen(); break;
            case 52: if (self.onFullScreen) self.onFullScreen(); break;
            default: break;
        }
    });
}

void MainComponent::reanalyse()
{
    if (currentSongId.isEmpty() || engine.getSong().isEmpty() || analyzer != nullptr)
        return;
    if (! engine.getSong().userEditedStructure)
    {
        startAnalysis (currentSongId, true);
        return;
    }
    auto opts = juce::MessageBoxOptions().withTitle ("Sostituire le parti?")
                    .withMessage ("Le hai modificate tu.")
                    .withButton ("Sostituisci").withButton ("Solo la griglia").withButton ("Annulla")
                    .withAssociatedComponent (this);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showAsync (opts, [safe] (int b)
    {
        if (safe == nullptr) return;
        if (b == 1) safe->engine.songForEditing().userEditedStructure = false;
        if (b == 1 || b == 2) safe->startAnalysis (safe->currentSongId, true);
    });
}

int MainComponent::outputsForTracks() const
{
    const int all = engine.getNumOutputChannels();
    return settings.monoLastOutput > 0 ? juce::jmin (all, settings.monoLastOutput) : all;
}

void MainComponent::applyOutputs()
{
    if (! settings.monoPerTrack || engine.getSong().isEmpty() || engine.isPlaying() || deckAudible()) return;
    auto& song = engine.songForEditing();
    song.spreadOutputs (outputsForTracks());
    engine.reapplyMixFromSong();
    mixer.rebuild();
}

void MainComponent::spreadOutputs() // asked for this song: also over what was chosen by hand
{
    auto& song = engine.songForEditing();
    song.manualOutputs = false;
    song.spreadOutputs (outputsForTracks());
    engine.reapplyMixFromSong();
    mixer.rebuild();
    const int outs = outputsForTracks();
    transientStatus = outs <= 2 ? juce::String ("Con due uscite tutto resta in stereo su 1-2")
                    : engine.numStems() > outs ? "Uscite usate: " + juce::String (outs) + ". Alcune tracce la condividono"
                                               : "Tracce sulle uscite 1-" + juce::String (engine.numStems());
    syncCurrentSong();
}

void MainComponent::toggleGeneratedGuide()
{
    engine.setGeneratedGuide (! engine.getSong().generatedGuide);
    mixer.rebuild();
    if (engine.getSong().generatedGuide && ! engine.hasGuideKit())
        chooseGuideKit();
}

// ---------------------------------------------------------------------------------------------
// Files dropped on the window
// ---------------------------------------------------------------------------------------------

namespace
{
const char* const audioPatterns = "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a;*.ogg";

juce::Array<juce::File> audioFilesIn (const juce::File& folder)
{
    auto files = folder.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false, audioPatterns);
    files.sort();
    return files;
}
} // namespace

bool MainComponent::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& p : files)
        if (const juce::File f (p); f.isDirectory() || f.hasFileExtension ("wav;mp3;flac;aif;aiff;m4a;ogg;sequenza"))
            return true;
    return false;
}

void MainComponent::filesDropped (const juce::StringArray& paths, int, int)
{
    setDropping (false);
    juce::Array<juce::File> files;
    juce::File folder;
    for (const auto& p : paths)
    {
        const juce::File f (p);
        if (f.hasFileExtension (songinfo::extension))
        {
            juce::Component::SafePointer<MainComponent> safe (this);
            juce::MessageManager::callAsync ([safe, f] { if (safe != nullptr) safe->openSidecar (f); });
            return;
        }
        if (! f.isDirectory())
        {
            if (f.hasFileExtension ("wav;mp3;flac;aif;aiff;m4a;ogg"))
                files.add (f);
            continue;
        }
        auto inside = audioFilesIn (f);
        if (inside.isEmpty()) // "Song/Stems/*.wav"
        {
            juce::Array<juce::File> full;
            for (const auto& d : f.findChildFiles (juce::File::findDirectories, false))
                if (! audioFilesIn (d).isEmpty()) full.add (d);
            if (full.size() > 1)
            {
                transientStatus = "Qui ci sono piu' canzoni: trascinane una alla volta";
                return;
            }
            if (full.size() == 1) inside = audioFilesIn (full[0]);
        }
        if (! inside.isEmpty()) folder = f;
        files.addArray (inside);
    }
    if (files.isEmpty())
    {
        transientStatus = "Nessun file audio qui dentro";
        return;
    }
    lastFolder = folder != juce::File() ? folder : files.getReference (0).getParentDirectory(); // its name is the title we propose
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::MessageManager::callAsync ([safe, files]
    {
        if (safe == nullptr) return;
        if (safe->canAddTracks()) safe->askAddOrNew (files);
        else safe->askSongDetails (files);
    }); // after the drag is over
}

void MainComponent::paintOverChildren (juce::Graphics& g)
{
    if (! dropping) return;
    g.fillAll (ui::solid (ui::col::bg).withAlpha (0.82f));
    g.setColour (ui::col::accent);
    g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (24.0f), 18.0f, 2.0f);
    g.setFont (ui::heavy (30.0f));
    g.drawText (canAddTracks() ? "Rilascia le tracce" : "Rilascia per creare la canzone", getLocalBounds(), juce::Justification::centred, true);
}

void MainComponent::updateWelcome()
{
    const bool show = currentSongId.isEmpty();
    if (show && welcome == nullptr)
    {
        welcome = std::make_unique<WelcomePanel> (*this);
        addAndMakeVisible (*welcome);
        resized();
    }
    else if (! show && welcome != nullptr)
    {
        welcome.reset();
        resized();
    }
    for (juce::Component* c : { (juce::Component*) &sectionBar, (juce::Component*) &timeline, (juce::Component*) &mixer, (juce::Component*) &timelineButton })
        c->setVisible (! show);
    for (auto* b : { &editButton, &keyButton, &keyMapButton, &midiMapButton })
        b->setVisible (! show);
    refreshMapMode();
    if (show != wasWelcome)
    {
        wasWelcome = show;
        resized();
        repaint();
    }
}

void MainComponent::chooseFiles()
{
    chooser = std::make_unique<juce::FileChooser> ("Scegli le tracce (WAV, MP3, FLAC, AIFF)", lastFolder, "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a;*.sequenza");
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::canSelectMultipleItems;

    chooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc)
    {
        auto files = fc.getResults();
        juce::File work;
        for (int i = files.size(); --i >= 0;)
            if (files[i].hasFileExtension (songinfo::extension)) { work = files[i]; files.remove (i); }
        if (files.isEmpty() && work != juce::File())
        {
            openSidecar (work);
            return;
        }
        if (! files.isEmpty())
        {
            lastFolder = files.getReference (0).getParentDirectory();
            askSongDetails (files);
        }
    });
}

// The window of a new multitrack, or, if its folder already has the work done on it, that one
void MainComponent::askSongDetails (const juce::Array<juce::File>& files)
{
    if (const auto f = songinfo::sidecarFor (files); f.existsAsFile())
        offerSidecar (f, files);
    else
        askNewSong (files);
}

void MainComponent::offerSidecar (const juce::File& f, const juce::Array<juce::File>& files)
{
    const auto song = songinfo::fromSidecar (library, f);
    if (! song.has_value()) { askNewSong (files); return; }
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle (juce::String::fromUTF8 (song->title.c_str()))
                       .withMessage (juce::String ((int) song->sections.size()) + " parti, "
                                     + juce::String ((int) song->arrangements.size()) + " arrangiamenti, " + juce::String (juce::roundToInt (song->tempo.initialBpm())) + " BPM.\n"
                                     + f.getLastModificationTime().formatted ("%d/%m/%Y %H:%M"))
                       .withButton ("Usa").withButton ("Da capo").withButton ("Annulla")
                       .withAssociatedComponent (this);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showAsync (options, [safe, f, files] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->openSidecar (f);
        else if (r == 2) safe->askNewSong (files);
    });
}

void MainComponent::openSidecar (const juce::File& f)
{
    auto song = songinfo::fromSidecar (library, f);
    if (! song.has_value())
    {
        transientStatus = "Questo file non e' un brano di Sequenze";
        return;
    }
    // the same multitrack is already in the library: this work takes its place
    juce::String id;
    if (! song->isEmpty())
        for (const auto& s : library.songs())
            if (s.song.tracks.size() > 0 && s.song.tracks[0].file == song->tracks[0].file) { id = s.id; break; }
    if (id.isNotEmpty() && id == currentSongId && (engine.isPlaying() || deckAudible()))
    {
        transientStatus = "Ferma la riproduzione";
        return;
    }
    if (id.isNotEmpty())
    {
        if (id == currentSongId) currentSongId.clear(); // what is on screen is not saved over it
        song->ltcStart.clear(); // the timecode stays the one it has here
        library.updateSong (id, *song);
        setlistPanel.refresh();
    }
    else
        id = addToLibrary (*song);
    sidecars.adopt (id, f);
    loadSongById (id);
}

void MainComponent::askNewSong (const juce::Array<juce::File>& files)
{
    const auto found = songinfo::lookInFiles (files); // the tags of the files
    auto* w = new ui::Dialog ("Nuovo brano", {}, this);
    auto* well = new songinfo::CoverWell();
    well->set (found.cover);
    w->addTextEditor ("title", lastFolder.getFileName(), "Titolo");
    w->addTextEditor ("artist", found.artist, "Autore");
    w->addTextEditor ("album", found.album, "Album");
    w->addCustomComponent (well);
    w->addTextEditor ("key", found.key, "Tonalita'");
    w->addTextEditor ("bpm", found.bpm, "BPM");
    w->addComboBox ("meter", meterNames ("Automatica"), "Metrica");
    w->addButton ("Apri", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    w->enterModalState (true,
                        juce::ModalCallbackFunction::create ([this, w, files, cover = std::shared_ptr<songinfo::CoverWell> (well)] (int result)
                        {
                            if (result == 1)
                            {
                                addNewSong (songFromFiles (files, w->getTextEditorContents ("title"),
                                                   w->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue(), 0.0,
                                                   w->getTextEditorContents ("key").trim(),
                                                   meterAt (w->getComboBoxComponent ("meter")->getSelectedItemIndex() - 1),
                                                   w->getTextEditorContents ("artist"), w->getTextEditorContents ("album"), cover->get()));
                            }
                        }),
                        true);
}

void MainComponent::askEmptySong()
{
    auto* w = new ui::Dialog ("Canzone vuota", {}, this);
    w->addTextEditor ("title", "Nuovo brano", "Titolo");
    w->addTextEditor ("bpm", juce::String (settings.lastBpm), "BPM");
    w->addComboBox ("meter", meterNames ({}), "Metrica");
    w->addButton ("Crea", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    w->enterModalState (true,
                        juce::ModalCallbackFunction::create ([this, w] (int result)
                        {
                            if (result == 1)
                                loadEmptySong (w->getTextEditorContents ("title"),
                                               w->getTextEditorContents ("bpm").replaceCharacter (',', '.').getDoubleValue(),
                                               meterAt (w->getComboBoxComponent ("meter")->getSelectedItemIndex()));
                        }),
                        true);
}

void MainComponent::choosePad()
{
    chooser = std::make_unique<juce::FileChooser> ("Scegli il pad (loop WAV, MP3, FLAC)", lastFolder, "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (! file.existsAsFile())
            return;

        lastFolder = file.getParentDirectory();
        const auto result = engine.loadPad (file);
        if (result.ok)
        {
            if (currentSongId.isNotEmpty())
            {
                engine.songForEditing().padFile = file.getFullPathName().toStdString(); // kept with the song
                syncCurrentSong();
            }
            padButton.setOn (true);
            engine.setPadPlaying (true);
        }
        transientStatus = result.message;
        repaint (footerBounds());
    });
}

// ---------------------------------------------------------------------------------------------
// Loading songs
// ---------------------------------------------------------------------------------------------

void MainComponent::buildDefaultSections (pbc::Song& song)
{
    // Placeholder structure until the user (or the guide) decides: whatever comes before bar 1 is a
    // count-in, then 8-bar blocks named after a typical order. Fix them in EDIT mode.
    song.sections.clear();
    const int first = song.firstAudioBar();
    const int last = juce::jmax (first + 1, (int) std::ceil (song.tempo.secondsToBar (juce::jmax (1.0, song.lengthSeconds)) - 1e-6));

    if (first < 0)
    {
        pbc::Section s;
        s.startBar = first;
        s.lengthBars = -first;
        song.sections.push_back (s);
    }
    for (int bar = juce::jmax (0, first); bar < last; bar += 8)
    {
        pbc::Section s;
        s.startBar = bar;
        s.lengthBars = juce::jmin (8, last - bar);
        song.sections.push_back (s);
    }
    const int firstMain = first < 0 ? 1 : 0;
    const int numMain = (int) song.sections.size() - firstMain;
    if (first < 0)
        pbc::setSectionPart (song, 0, pbc::CountIn);
    for (int i = 0; i < numMain; ++i)
        pbc::setSectionPart (song, firstMain + i, pbc::guessedPartForIndex (i, numMain));
}

static pbc::Track trackFromFile (const juce::File& f)
{
    pbc::Track t;
    t.name = f.getFileNameWithoutExtension().toStdString();
    t.file = f.getFullPathName().toStdString();
    t.outputPair = 0; // all stems to outputs 1-2 until routed in the mixer (saved with the song)
    t.role = (int) pbc::guessTrackRole (t.name); // click / guide / drums / vocals / music
    return t;
}

pbc::Song MainComponent::songFromFiles (const juce::Array<juce::File>& files, const juce::String& title,
                                               double bpm, double firstBarSeconds, const juce::String& key,
                                               std::optional<pbc::TimeSignature> meter,
                                               const juce::String& artist, const juce::String& album, const juce::Image& cover)
{
    const bool bpmGiven = bpm > 0.0;
    bpm = juce::jlimit (30.0, 300.0, bpmGiven ? bpm : 120.0);
    firstBarSeconds = juce::jmax (0.0, firstBarSeconds);

    const double given = bpmGiven ? bpm : 0.0;
    pbc::Song song;
    song.title = (title.trim().isEmpty() ? juce::String ("Nuovo brano") : title.trim()).toStdString();
    song.tempo = pbc::TempoMap (bpm, meter.value_or (pbc::TimeSignature { 4, 4 }), firstBarSeconds);
    song.meterChosen = meter.has_value();
    song.chartBpm = given;
    song.key = key.toStdString();
    song.artist = artist.trim().toStdString();
    song.album = album.trim().toStdString();
    song.cover = songinfo::saveCover (library, cover);

    for (const auto& f : files)
    {
        song.tracks.push_back (trackFromFile (f));

        if (const auto r = disk::openReader (f))
            song.lengthSeconds = juce::jmax (song.lengthSeconds, (double) r->lengthInSamples / r->sampleRate);
    }
    // stems in a sensible order: click and guide first (like the original app)
    std::stable_sort (song.tracks.begin(), song.tracks.end(), [] (const pbc::Track& x, const pbc::Track& y)
    {
        auto rank = [] (int role) { return role == (int) pbc::TrackRole::Click ? 0 : role == (int) pbc::TrackRole::Guide ? 1 : 2; };
        return rank (x.role) < rank (y.role);
    });
    buildDefaultSections (song);
    return song;
}

juce::String MainComponent::loadSongFromFiles (const juce::Array<juce::File>& files, const juce::String& title,
                                               double bpm, double firstBarSeconds, const juce::String& key,
                                               std::optional<pbc::TimeSignature> meter,
                                               const juce::String& artist, const juce::String& album, const juce::Image& cover)
{
    const auto id = addToLibrary (songFromFiles (files, title, bpm, firstBarSeconds, key, meter, artist, album, cover));
    loadSongById (id);
    startAnalysis (id);
    return id;
}

// ---------------------------------------------------------------------------------------------
// One song, its keys inside
// ---------------------------------------------------------------------------------------------
void MainComponent::addNewSong (const pbc::Song& song)
{
    auto asNew = [this] (const pbc::Song& s)
    {
        const auto id = addToLibrary (s);
        loadSongById (id);
        startAnalysis (id);
    };
    syncCurrentSong();
    const LibrarySong* twin = nullptr;
    for (const auto& ls : library.songs())
        if (! ls.song.isEmpty() && pbc::sameTitle (ls.song.title, song.title)) { twin = &ls; break; }
    if (twin == nullptr) { asNew (song); return; }

    const juce::String key (song.key), old (twin->song.key);
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle ("\"" + juce::String (twin->song.title) + "\" c'e' gia'" + (old.isEmpty() ? juce::String() : " in " + old))
                       .withButton (key.isEmpty() ? juce::String ("Altra tonalita'") : "Aggiungi in " + key).withButton ("Brano a parte").withButton ("Annulla")
                       .withAssociatedComponent (this);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showAsync (options, [safe, song, asNew, id = twin->id] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->addAsKey (id, song);
        else if (r == 2) asNew (song);
    });
}

juce::String MainComponent::mergeProblem (pbc::MergeProblem p, const pbc::Song& a, const pbc::Song& b) const
{
    if (p == pbc::MergeProblem::Length)
        return "Durate diverse: " + formatShort (a.lengthSeconds) + " e " + formatShort (b.lengthSeconds) + ".";
    if (p == pbc::MergeProblem::Key)
        return "Scrivi prima la tonalita' originale di tutte e due.";
    return "Una delle due non ha tracce.";
}

void MainComponent::addAsKey (const juce::String& id, pbc::Song other)
{
    syncCurrentSong();
    const auto* ls = library.findSong (id);
    if (ls == nullptr) return;
    if (id == currentSongId && (engine.isPlaying() || deckAudible())) { transientStatus = "Ferma la riproduzione"; return; }
    auto song = ls->song;
    const auto r = pbc::mergeKeys (song, other);
    if (r.problem != pbc::MergeProblem::None)
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "Non si puo' aggiungere", mergeProblem (r.problem, song, other), "OK", this);
        return;
    }
    library.keepKeys (id);
    library.updateSong (id, song);
    if (id == currentSongId) currentSongId.clear(); // loaded again, with the new key inside
    if (r.added > 0) rememberKey (id, juce::String (pbc::keyCode (song, r.map[0])));
    loadSongById (id);
    transientStatus = r.added > 0 ? juce::String (song.title) + ": aggiunta la tonalita' " + juce::String (other.key) : juce::String ("Questa tonalita' c'e' gia'");
    setlistPanel.refresh();
}

void MainComponent::askMerge (const juce::String& id, const juce::String& otherId)
{
    syncCurrentSong();
    const auto *a = library.findSong (id), *b = library.findSong (otherId);
    if (a == nullptr || b == nullptr || id == otherId) return;
    juce::String stop;
    if (engine.isPlaying() || deckAudible()) stop = "Ferma la riproduzione.";
    else if (transposer != nullptr && (transposeSongId == id || transposeSongId == otherId)) stop = "Aspetta che la tonalita' sia pronta.";
    else
    {
        auto test = a->song;
        if (const auto r = pbc::mergeKeys (test, b->song); r.problem != pbc::MergeProblem::None) stop = mergeProblem (r.problem, a->song, b->song);
    }
    if (stop.isNotEmpty())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::NoIcon, "Non si possono unire", stop, "OK", this);
        return;
    }
    auto line = [] (const pbc::Song& s)
    {
        juce::String keys (s.key);
        for (const auto& v : s.versions) keys << ", " << juce::String (v.key);
        return keys + ": " + juce::String ((int) s.sections.size()) + " parti, " + juce::String ((int) s.arrangements.size()) + (s.arrangements.size() == 1 ? " arrangiamento" : " arrangiamenti");
    };
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle ("Quale lavoro tieni?")
                       .withMessage ("1.  " + line (a->song) + "\n2.  " + line (b->song) + "\n\nLe tonalita' restano tutte.")
                       .withButton ("Tieni 1").withButton ("Tieni 2").withButton ("Annulla")
                       .withAssociatedComponent (this);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showAsync (options, [safe, id, otherId] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->mergeSongs (id, otherId);
        else if (r == 2) safe->mergeSongs (otherId, id);
    });
}

void MainComponent::mergeSongs (const juce::String& keepId, const juce::String& goneId)
{
    if (engine.isPlaying() || deckAudible()) { transientStatus = "Ferma la riproduzione"; return; }
    syncCurrentSong();
    const auto *a = library.findSong (keepId), *b = library.findSong (goneId);
    if (a == nullptr || b == nullptr) return;
    auto song = a->song;
    const auto gone = b->song;
    const auto r = pbc::mergeKeys (song, gone);
    if (r.problem != pbc::MergeProblem::None) { transientStatus = mergeProblem (r.problem, song, gone); return; }
    if (library.backUp (goneId) == juce::File()) { transientStatus = "Non riesco a scrivere nella cartella di Sequenze: non ho unito nulla"; return; }

    retireDeck();
    const bool reload = currentSongId == keepId || currentSongId == goneId;
    library.updateSong (keepId, song);
    library.replaceSong (goneId, keepId, [&] (const juce::String& code) -> juce::String
    {
        const int v = pbc::versionForCode (gone, code.toStdString());
        return v >= -1 ? juce::String (pbc::keyCode (song, r.map[(size_t) (v + 1)])) : code;
    });
    if (reload) currentSongId.clear();
    if (queuedSongId == goneId) queuedSongId.clear();
    library.removeSong (goneId);
    if (setlistPanel.onSongRemovedFromLibrary) setlistPanel.onSongRemovedFromLibrary (goneId);
    setlistPanel.refresh();
    if (reload) loadSongById (keepId);
    transientStatus = juce::String (song.title) + ": unite, " + juce::String ((int) song.versions.size() + 1) + " tonalita'";
}

void MainComponent::loadEmptySong (const juce::String& title, double bpm, std::optional<pbc::TimeSignature> meter)
{
    bpm = juce::jlimit (30.0, 300.0, bpm > 0.0 ? bpm : 100.0);
    settings.lastBpm = bpm;

    pbc::Song song;
    song.title = (title.trim().isEmpty() ? juce::String ("Nuova canzone") : title.trim()).toStdString();
    song.tempo = pbc::TempoMap (bpm, meter.value_or (pbc::TimeSignature { 4, 4 }), 0.0);
    song.analysed = true; // no tracks: click, pad and the generated guide
    song.generatedGuide = true;
    loadSongById (addToLibrary (song));
}

juce::String MainComponent::addToLibrary (const pbc::Song& song)
{
    const auto id = library.addSong (song);
    if (auto* sl = library.findSetlist (setlistPanel.currentSetlistId()))
    {
        sl->songIds.add (id);
        library.saveSetlist (*sl);
        library.keepKeys (id);
    }
    setlistPanel.refresh();
    return id;
}

void MainComponent::syncCurrentSong()
{
    if (currentSongId.isNotEmpty() && library.findSong (currentSongId) != nullptr)
        if (library.updateSong (currentSongId, engine.getSong()))
            setlistPanel.refresh(); // title / key / BPM may have changed
}

void MainComponent::loadSongById (const juce::String& id)
{
    auto* ls = library.findSong (id);
    if (ls == nullptr)
        return;
    // the key this setlist asks for (-2: none, or still to be prepared)
    const auto* setlist = library.findSetlist (setlistPanel.currentSetlistId());
    const auto code = setlist != nullptr && setlist->songIds.contains (id) ? setlist->keyOf (id) : juce::String();
    const int wanted = code.isEmpty() || ls->song.isEmpty() ? -2 : pbc::versionForCode (id == currentSongId ? engine.getSong() : ls->song, code.toStdString());
    if (id == currentSongId)
    {
        queuedSongId.clear();
        opening.reset();
        if (wanted != -2 && wanted != engine.getSong().activeVersion && pendingKeyVersion == -2) selectKeyVersion (wanted); // from another setlist
        return;
    }
    if (engine.isPlaying() || (deckAudible() && id != deckSongId))
    {
        queuedSongId = id; // loads as soon as the current song stops: its files are opened meanwhile, behind what plays
        if (auto next = ls->song; ! next.isEmpty())
        {
            if (wanted != -2) next.activeVersion = wanted;
            if (opening == nullptr || opening->id != id || opening->version != next.activeVersion) opening = openFiles (id, next);
        }
        else opening.reset();
        transientStatus = "Prossima: " + juce::String (ls->song.title) + " (parte quando fermi)";
        setlistPanel.setCurrent (currentSongId, queuedSongId);
        return;
    }

    pbc::Song song = ls->song;
    song.dropEmptyFirstBar();
    if (wanted != -2) song.activeVersion = wanted;
    // The files are opened in the background: on an external disk that takes from half a second to many (asleep).
    // When it is quick, as for songs kept on this computer, it is done before anyone notices.
    if (! song.isEmpty())
    {
        if (opening == nullptr || opening->id != id || opening->version != song.activeVersion) opening = openFiles (id, song);
        if (! opening->done.wait (opening->waited ? 0 : 12))
        {
            opening->waited = true;
            queuedSongId.clear();
            setlistPanel.setCurrent (currentSongId, id);
            wake();
            return; // timerCallback() comes back here
        }
    }
    const auto opened = std::move (opening); // open until the engine has them
    const bool playNow = std::exchange (playWhenOpen, false);

    if (pendingKeyVersion != -2) // chosen while it played: it belongs to that song, not to the next one
    {
        if (currentSongId.isNotEmpty() && pendingKeyVersion < (int) engine.getSong().versions.size()) engine.songForEditing().activeVersion = pendingKeyVersion;
        pendingKeyVersion = -2;
    }
    syncCurrentSong();
    pendingAnalysis.reset();
    if (peakBuilder != nullptr) // it stops when it can: nobody waits for it
    {
        peakBuilder->signalThreadShouldExit();
        disk::letGo (std::shared_ptr<PeakBuilder> (std::move (peakBuilder)));
    }

    if (settings.monoPerTrack) song.spreadOutputs (outputsForTracks());
    const auto result = engine.loadSong (song, lastFolder);
    currentSongId = id;
    queuedSongId.clear();
    ++songSerial;
    transientStatus = result.ok ? juce::String() : result.message;
    if (! result.ok || result.missing > 0)
    {
        transientStatus = result.message;
        logDiagnosis ("file mancanti: " + juce::String (song.title) + " - " + result.message);
        // never a question in the middle of a service: only when nothing sounds
        if (const int missing = countMissingFiles (song); missing > 0 && ! deckAudible() && ! engine.isPadPlaying())
            offerRelink (id, missing);
    }
    engine.setClickEnabled (song.clickEnabledByDefault()); // multitracks carry their own click: opt in from the mixer (saved per song)
    afterSongLoaded (result.message, result.ok, song.isEmpty());
    taps.clear();
    engine.setClickHeld (false);
    giveHitsToTimeline();
    timeline.setGridLocked (true);
    if (timeline.isEditMode()) scanRhythm();
    resetUndo();
    updateWelcome();
    if (result.ok && ! song.isEmpty())
        startPeaks (engine.getSong());
    if (code.isNotEmpty() && wanted == -2 && ! song.isEmpty())
        transientStatus = juce::String (song.title) + ": la tonalita' " + juce::String (pbc::keyNameForCode (song, code.toStdString())) + " non e' pronta, suona in " + juce::String (song.currentKey());
    setlistPanel.setCurrent (currentSongId, queuedSongId);
    saveAppSettings();

    if (! song.analysed && ! song.isEmpty())
        startAnalysis (id);
    if (playNow && result.ok) // Play was pressed while it was opening
        engine.play();
}

std::shared_ptr<MainComponent::Opening> MainComponent::openFiles (const juce::String& id, const pbc::Song& song)
{
    auto o = std::make_shared<Opening>();
    o->id = id;
    o->version = song.activeVersion;
    std::vector<juce::File> list;
    for (size_t i = 0; i < song.tracks.size(); ++i)
        if (song.tracks[i].active)
            list.push_back (resolveSongPath (song.fileForTrack (i)));
    // (if nobody wants it any more, the job lets go at the next file)
    filePool.addJob ([list, w = std::weak_ptr<Opening> (o)]
    {
        for (const auto& f : list)
        {
            const auto keep = w.lock();
            if (keep == nullptr) return;
            disk::giveWay ([&] { return keep.use_count() == 1; });
            keep->files.push_back (disk::AudioFile::open (f));
        }
        if (const auto keep = w.lock()) keep->done.signal();
    });
    return o;
}

// ---------------------------------------------------------------------------------------------
// The songs of the setlist, kept on this computer too
// ---------------------------------------------------------------------------------------------
void MainComponent::updateCopies()
{
    auto& copies = disk::Copies::get();
    copies.setHeld (engine.isPlaying() || deckAudible() || engine.isClickFirst() || opening != nullptr);
    if (engine.isPlaying() || deckAudible()) return;
    std::vector<juce::File> list;
    if (settings.localCopies)
    {
        auto add = [&] (const juce::File& f) { if (f != juce::File() && disk::isExternal (f) && std::find (list.begin(), list.end(), f) == list.end()) list.push_back (f); };
        auto addSong = [&] (const juce::String& id, const juce::String& code)
        {
            const auto* ls = library.findSong (id);
            if (ls == nullptr) return;
            auto song = ls->song; // the key this setlist asks for
            if (code.isNotEmpty())
                if (const int v = pbc::versionForCode (song, code.toStdString()); v != -2) song.activeVersion = v;
            for (size_t i = 0; i < song.tracks.size(); ++i)
                if (song.tracks[i].active) add (resolveSongPath (song.fileForTrack (i)));
            for (const auto& lane : song.loopLanes) add (resolveSongPath (lane.file));
            juce::File pad;
            int pitch = -1;
            if (resolveSongPad (song, pad, pitch) == PadPick::File) add (pad);
        };
        if (const auto* sl = library.findSetlist (setlistPanel.currentSetlistId()))
            for (const auto& id : sl->songIds) addSong (id, sl->keyOf (id));
    }
    copies.want (list);
}

// ---------------------------------------------------------------------------------------------
// Undo / redo
// ---------------------------------------------------------------------------------------------

void MainComponent::resetUndo()
{
    undoStack.clear();
    redoStack.clear();
    stableJson = liveJson = Library::songToJson (engine.getSong());
    changing = false;
}

void MainComponent::trackUndo()
{
    if (currentSongId.isEmpty())
        return;
    const auto json = Library::songToJson (engine.getSong());
    const auto now = juce::Time::getMillisecondCounter();
    if (json != liveJson)
    {
        if (! changing) // first change after a quiet moment: the state before it is one undo step
        {
            undoStack.push_back (stableJson);
            if (undoStack.size() > 200) undoStack.erase (undoStack.begin());
            redoStack.clear();
            changing = true;
        }
        liveJson = json;
        lastChangeMs = now;
    }
    else if (changing && now - lastChangeMs > 700)
    {
        changing = false;
        stableJson = liveJson;
    }
}

void MainComponent::restoreSnapshot (const juce::String& json)
{
    const auto restored = Library::songFromVar (juce::JSON::parse (json));
    const auto& cur = engine.getSong();
    if (restored.activeVersion != cur.activeVersion)
        rememberKey (currentSongId, juce::String (pbc::keyCode (restored, restored.activeVersion)));

    // same audio files and key version: replaced in place (also while playing, unless the grid changes)
    bool sameAudio = restored.tracks.size() == cur.tracks.size() && restored.activeVersion == cur.activeVersion
                     && restored.versions.size() == cur.versions.size();
    for (size_t i = 0; sameAudio && i < cur.tracks.size(); ++i)
        sameAudio = restored.tracks[i].file == cur.tracks[i].file && restored.tracks[i].active == cur.tracks[i].active
                 && restored.fileForTrack (i) == cur.fileForTrack (i);

    bool sameLoops = restored.loopLanes.size() == cur.loopLanes.size();
    for (size_t i = 0; sameLoops && i < cur.loopLanes.size(); ++i)
        sameLoops = restored.loopLanes[i].file == cur.loopLanes[i].file;

    if (sameAudio)
    {
        engine.songForEditing() = restored;
        if (! sameLoops) engine.prepareLoops();
        engine.notifyStructureChanged();
        engine.reapplyMixFromSong();
        mixer.rebuild();
        timeline.repaint();
        sectionBar.songChanged();
    }
    else
    {
        const auto result = engine.loadSong (restored, lastFolder);
        ++songSerial;
        afterSongLoaded (result.message, result.ok, restored.isEmpty());
        if (result.ok && ! restored.isEmpty())
            startPeaks (engine.getSong());
    }
    stableJson = liveJson = Library::songToJson (engine.getSong());
    changing = false;
    syncCurrentSong();
    repaint();
}

// ---------------------------------------------------------------------------------------------
// Transpose button
// ---------------------------------------------------------------------------------------------

void MainComponent::updateKeyButton()
{
    const auto& song = engine.getSong();
    juce::String text;
    if (transposer != nullptr && transposeSongId == currentSongId)
        text = juce::String (juce::roundToInt (transposer->progress() * 100.0f)) + "%";
    else if (song.activeVersion >= 0 && song.versions[(size_t) song.activeVersion].generated)
    {
        const int st = song.versions[(size_t) song.activeVersion].semitones;
        text = (song.currentKey().empty() ? juce::String ("Tono") : juce::String (song.currentKey()))
             + "  " + (st > 0 ? "+" : "") + juce::String (st);
    }
    else
        text = song.currentKey().empty() ? juce::String ("Tono") : "Tono " + juce::String (song.currentKey());
    if (ui::board() && ! (transposer != nullptr && transposeSongId == currentSongId))
        text = song.currentKey().empty() ? juce::String ("-") : juce::String (song.currentKey()); // the key alone
    keyButton.setText (text);
    keyButton.setOn (song.activeVersion >= 0);
    keyButton.setEnabled (! song.isEmpty() && currentSongId.isNotEmpty());
}

const pbc::Song* MainComponent::songOf (const juce::String& id)
{
    if (id.isNotEmpty() && id == currentSongId) return &engine.getSong();
    const auto* ls = library.findSong (id);
    return ls != nullptr ? &ls->song : nullptr;
}

// a key that will not be made after all: back to the one in use
void MainComponent::forgetWanted (const juce::String& songId, int semitones)
{
    const auto* s = songOf (songId);
    const auto* sl = library.findSetlist (setlistPanel.currentSetlistId());
    if (s != nullptr && sl != nullptr && sl->keyOf (songId) == juce::String (pbc::transposedCode (semitones)))
        rememberKey (songId, juce::String (pbc::keyCode (*s, s->activeVersion)));
}

void MainComponent::cancelTransposing()
{
    transposer.reset();
    const auto waiting = transposeQueue;
    transposeQueue.clear();
    if (transposeUse) forgetWanted (transposeSongId, transposeSemitones);
    for (const auto& w : waiting) if (w.use) forgetWanted (w.songId, w.semitones);
    transposeLabel.clear();
    transientStatus = "Preparazione annullata";
}

void MainComponent::rememberKey (const juce::String& songId, const juce::String& code)
{
    library.setKeyIn (setlistPanel.currentSetlistId(), songId, code);
    setlistPanel.refresh();
}

void MainComponent::chooseKey (const juce::String& songId, int version)
{
    if (songId == currentSongId) { selectKeyVersion (version); return; }
    auto* ls = library.findSong (songId);
    if (ls == nullptr || version >= (int) ls->song.versions.size()) return;
    if (deckAudible() && songId == deckSongId)
    {
        transientStatus = "Questa canzone sta gia' suonando";
        return;
    }
    rememberKey (songId, juce::String (pbc::keyCode (ls->song, version)));
    auto song = ls->song;
    song.activeVersion = version;
    library.updateSong (songId, song);
    if (songId == deckSongId) retireDeck(); // it was ready in the other key
    deckFailedFor.clear();
    setlistPanel.refresh();
}

void MainComponent::showKeyMenu (const juce::String& id, juce::Rectangle<int> screenArea)
{
    if (id == currentSongId) syncCurrentSong();
    const auto* found = songOf (id);
    if (found == nullptr || found->isEmpty())
        return;
    const auto& song = *found;
    const juce::String original (song.key);
    const bool here = id == currentSongId;
    int active = song.activeVersion;
    if (auto* sl = library.findSetlist (setlistPanel.currentSetlistId()); sl != nullptr && ! here && sl->keyOf (id).isNotEmpty())
        active = pbc::versionForCode (song, sl->keyOf (id).toStdString());

    juce::PopupMenu m;
    m.addSectionHeader (juce::String (song.title));
    auto add = [&m] (int itemId, const juce::String& name, const juce::String& note, bool ticked)
    {
        juce::PopupMenu::Item item (name);
        item.itemID = itemId;
        item.isTicked = ticked;
        item.shortcutKeyDescription = note;
        m.addItem (std::move (item));
    };
    add (1, original.isEmpty() ? juce::String ("Originale") : original, original.isEmpty() ? juce::String() : juce::String ("originale"), active == -1);
    for (size_t i = 0; i < song.versions.size(); ++i)
    {
        const auto& v = song.versions[i];
        add (10 + (int) i, juce::String (v.key), v.generated ? (v.semitones > 0 ? "+" : "") + juce::String (v.semitones) : juce::String ("file"), active == (int) i);
    }

    juce::PopupMenu other;
    for (int st = 6; st >= -6; --st)
    {
        if (st == 0) { other.addSeparator(); continue; }
        const auto name = song.key.empty() ? std::string() : pbc::transposeKeyName (song.key, st);
        if (pbc::versionForCode (song, pbc::transposedCode (st)) >= 0) continue; // it is in the list above
        juce::PopupMenu::Item item (name.empty() ? (st > 0 ? "+" : "") + juce::String (st) : juce::String (name));
        item.itemID = 100 + st;
        if (! name.empty()) item.shortcutKeyDescription = (st > 0 ? "+" : "") + juce::String (st);
        other.addItem (std::move (item));
    }
    m.addSeparator();
    m.addSubMenu ("Trasponi", other);
    if (here) m.addItem (4, "Aggiungi file in altra tonalita'...");

    bool anyGenerated = false;
    for (const auto& v : song.versions) anyGenerated |= v.generated;
    if (transposer != nullptr) m.addItem (3, "Annulla la preparazione");
    if (here && anyGenerated) m.addItem (2, "Elimina le trasposte", ! engine.isPlaying());

    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (screenArea).withMinimumWidth (170), [safe, id] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        if (r == 1) self.chooseKey (id, -1);
        else if (r == 2) self.deleteGeneratedVersions();
        else if (r == 3) self.cancelTransposing();
        else if (r == 4) self.addKeyVersionFromFiles();
        else if (r >= 10 && r < 90) self.chooseKey (id, r - 10);
        else if (r >= 94 && r <= 106) self.transpose (id, r - 100, true);
    });
}

void MainComponent::undo()
{
    trackUndo();
    if (changing) { changing = false; stableJson = liveJson; }
    if (undoStack.empty())
    {
        transientStatus = "Niente da annullare";
        return;
    }
    const auto target = undoStack.back();
    const auto& tempoNow = engine.getSong().tempo;
    const auto tempoThen = Library::songFromVar (juce::JSON::parse (target)).tempo;
    if (engine.isPlaying() && (std::abs (tempoNow.initialBpm() - tempoThen.initialBpm()) > 1e-9
                               || std::abs (tempoNow.firstBarSeconds() - tempoThen.firstBarSeconds()) > 1e-9))
    {
        transientStatus = "Ferma la riproduzione per annullare una modifica della griglia";
        return;
    }
    undoStack.pop_back();
    redoStack.push_back (stableJson);
    restoreSnapshot (target);
    transientStatus = "Annullato";
}

void MainComponent::redo()
{
    trackUndo();
    if (changing) { changing = false; stableJson = liveJson; }
    if (redoStack.empty())
    {
        transientStatus = "Niente da ripetere";
        return;
    }
    const auto target = redoStack.back();
    if (engine.isPlaying())
    {
        const auto tempoThen = Library::songFromVar (juce::JSON::parse (target)).tempo;
        if (std::abs (engine.getSong().tempo.firstBarSeconds() - tempoThen.firstBarSeconds()) > 1e-9
            || std::abs (engine.getSong().tempo.initialBpm() - tempoThen.initialBpm()) > 1e-9)
        {
            transientStatus = "Ferma la riproduzione per ripetere una modifica della griglia";
            return;
        }
    }
    redoStack.pop_back();
    undoStack.push_back (stableJson);
    restoreSnapshot (target);
    transientStatus = "Ripetuto";
}

void MainComponent::chooseGuideKit()
{
    chooser = std::make_unique<juce::FileChooser> ("Cartella con gli annunci (Intro, Strofa, Coro, Bridge, 1, 2, 3, 4...)",
                                                   settings.guideKitFolder.isNotEmpty() ? juce::File (settings.guideKitFolder) : lastFolder);
    juce::Component::SafePointer<MainComponent> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [safe] (const juce::FileChooser& fc)
    {
        if (safe == nullptr || fc.getResult() == juce::File()) return;
        auto& self = *safe;
        const auto folder = fc.getResult().isDirectory() ? fc.getResult() : fc.getResult().getParentDirectory();
        const auto r = self.engine.loadGuideKit (folder);
        self.transientStatus = "Kit guida: " + r.message + (r.ok ? " (" + self.engine.guideKitCues().joinIntoString (", ") + ")" : juce::String());
        if (r.ok)
        {
            self.settings.guideKitFolder = folder.getFullPathName();
            self.saveAppSettings();
        }
        self.mixer.rebuild();
    });
}

void MainComponent::queueRelative (int direction)
{
    const auto from = queuedSongId.isNotEmpty() ? queuedSongId : currentSongId;
    const auto next = setlistPanel.nextSongInSetlist (from, direction);
    if (next.isNotEmpty())
        loadSongById (next);
}

// ---------------------------------------------------------------------------------------------
// Analysis: grid from the click, structure from the guide
// ---------------------------------------------------------------------------------------------

void MainComponent::startAnalysis (const juce::String& songId, bool force)
{
    auto* ls = library.findSong (songId);
    if (ls == nullptr || ls->song.isEmpty())
        return;
    if (songId == currentSongId)
        syncCurrentSong();
    if (force)
        ls->song.analysed = false;
    if (ls->song.analysed)
        return;
    if (analyzer != nullptr || engine.isPlaying() || deckAudible())
    {
        // one at a time, and never while playing live (whisper takes the CPU MainStage needs)
        analysisQueue.addIfNotAlreadyThere (songId);
        return;
    }

    juce::File click, guide;
    const auto& song = ls->song;
    for (size_t i = 0; i < song.tracks.size(); ++i)
    {
        const auto role = (pbc::TrackRole) song.tracks[i].role;
        const juce::File f (juce::String (song.tracks[i].file)); // the original key
        if (role == pbc::TrackRole::Click && ! disk::Copies::get().available (click)) click = f;
        if (role == pbc::TrackRole::Guide && ! disk::Copies::get().available (guide)) guide = f;
    }

    juce::Component::SafePointer<MainComponent> safe (this);
    analyzer = std::make_unique<GuideAnalyzer> (songId, click, guide, GuideAnalyzer::defaultModelFile(), settings.guideLanguage,
                                                [safe] (GuideAnalyzer::Result r)
    {
        juce::MessageManager::callAsync ([safe, r = std::move (r)]() mutable
        {
            if (safe != nullptr)
                safe->onAnalysisDone (std::move (r));
        });
    });
    if (song.meterChosen)
        analyzer->setMeter (song.tempo.timeSignature(), song.chartBpm);
    analyzer->startThread (juce::Thread::Priority::low);
}

juce::String MainComponent::applyAnalysisToSong (pbc::Song& song, const GuideAnalyzer::Result& r)
{
    juce::StringArray msg;
    if (r.gridOk)
    {
        song.tempo = r.tempo;
        juce::String g = "griglia dal click " + juce::String (song.tempo.initialBpm(), 1) + " BPM "
                       + juce::String (song.tempo.timeSignature().numerator) + "/" + juce::String (song.tempo.timeSignature().denominator);
        if (! r.grid.changes.empty()) g << " (" << (int) r.grid.changes.size() << " cambi di tempo)";
        if (! r.grid.accentFound) g << " - battuta 1 da verificare";
        msg.add (g);
    }

    bool structured = false;
    if (! song.userEditedStructure)
    {
        if (r.transcribed)
        {
            const auto marks = pbc::cueMarksFromPhrases (r.phrases, r.texts, song.tempo);
            structured = pbc::applyCueStructure (song, marks);
            const auto unnamed = std::count_if (marks.begin(), marks.end(), [] (const pbc::CueMark& m) { return m.part < 0; });
            msg.add (structured ? "struttura dalla guida: " + juce::String ((int) song.sections.size()) + " parti"
                                      + (unnamed > 0 ? " (" + juce::String ((int) unnamed) + " da nominare)" : juce::String())
                                : juce::String ("nessuna parte riconosciuta nella guida"));
        }
        if (! structured)
            buildDefaultSections (song);
    }
    song.fitSectionsToAudio();
    song.analysed = true;
    if (r.note.isNotEmpty())
        msg.add (r.note);
    return msg.joinIntoString ("  -  ");
}

void MainComponent::onAnalysisDone (GuideAnalyzer::Result r)
{
    if (analyzer != nullptr && analyzer->songId() == r.songId)
        analyzer.reset();

    if (! r.onsets.empty())
    {
        auto& h = songHits[r.songId];
        h.clear();
        for (double t : r.onsets) h.push_back ({ t, 1.0f });
    }

    if (r.songId == currentSongId)
    {
        if (engine.isPlaying())
        {
            pendingAnalysis = std::make_unique<GuideAnalyzer::Result> (std::move (r)); // never move the grid under a live song
            return;
        }
        const auto message = applyAnalysisToSong (engine.songForEditing(), r);
        engine.notifyStructureChanged();
        giveHitsToTimeline();
        timeline.songChanged();
        timeline.zoomToFit();
        sectionBar.songChanged();
        transientStatus = juce::String (engine.getSong().title) + ": " + message;
        syncCurrentSong();
        repaint();
    }
    else if (auto* ls = library.findSong (r.songId))
    {
        pbc::Song song = ls->song;
        transientStatus = juce::String (song.title) + ": " + applyAnalysisToSong (song, r);
        library.updateSong (r.songId, song);
        setlistPanel.refresh();
    }

    while (! analysisQueue.isEmpty() && analyzer == nullptr)
    {
        const auto next = analysisQueue[0];
        analysisQueue.remove (0);
        startAnalysis (next);
    }
}

// ---------------------------------------------------------------------------------------------
// Speech model download (once, about 57 MB)
// ---------------------------------------------------------------------------------------------

struct MainComponent::ModelDownload : public juce::URL::DownloadTaskListener
{
    explicit ModelDownload (MainComponent& o) : owner (&o) {}
    void finished (juce::URL::DownloadTask*, bool success) override
    {
        auto safe = owner;
        juce::MessageManager::callAsync ([safe, success]
        {
            if (safe == nullptr) return;
            auto& self = *safe;
            const auto target = GuideAnalyzer::defaultModelFile();
            const auto part = target.getSiblingFile (target.getFileName() + ".part");
            const bool ok = success && part.getSize() > 10 * 1024 * 1024 && part.moveFileTo (target);
            part.deleteFile();
            self.modelDownload.reset();
            self.transientStatus = ok ? "Modello per la guida installato" : "Download del modello non riuscito";
            if (ok && self.currentSongId.isNotEmpty() && ! self.engine.getSong().userEditedStructure && ! self.engine.getSong().isEmpty())
                self.startAnalysis (self.currentSongId, true);
        });
    }
    juce::Component::SafePointer<MainComponent> owner;
    std::unique_ptr<juce::URL::DownloadTask> task;
};

void MainComponent::downloadModel()
{
    if (modelDownload != nullptr)
        return;
    const auto target = GuideAnalyzer::defaultModelFile();
    target.getParentDirectory().createDirectory();
    const auto part = target.getSiblingFile (target.getFileName() + ".part");
    part.deleteFile();

    modelDownload = std::make_unique<ModelDownload> (*this);
    modelDownload->task = juce::URL (GuideAnalyzer::modelUrl())
                              .downloadToFile (part, juce::URL::DownloadTaskOptions().withListener (modelDownload.get()));
    if (modelDownload->task == nullptr)
    {
        modelDownload.reset();
        transientStatus = "Download non disponibile: scarica " + GuideAnalyzer::modelUrl() + " in " + target.getFullPathName();
    }
}

// ---------------------------------------------------------------------------------------------
// App settings (impostazioni.json in the library folder)
// ---------------------------------------------------------------------------------------------

void MainComponent::saveAppSettings()
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("ltcChannel", settings.ltcChannel);
    o->setProperty ("ltcRateIndex", settings.ltcRateIndex);
    o->setProperty ("clickAccent", settings.clickAccent);
    o->setProperty ("clickQuarter", settings.clickQuarter);
    o->setProperty ("clickEighth", settings.clickEighth);
    o->setProperty ("clickSixteenth", settings.clickSixteenth);
    o->setProperty ("levellerOn", settings.levellerOn);
    o->setProperty ("levellerTarget", settings.levellerTarget);
    o->setProperty ("guideLanguage", settings.guideLanguage);
    o->setProperty ("guideKitFolder", settings.guideKitFolder);
    o->setProperty ("padFolder", settings.padFolder);
    o->setProperty ("padDefault", settings.padDefault);
    o->setProperty ("guideChannel", settings.guideChannel);
    o->setProperty ("clickChannel", settings.clickChannel);
    o->setProperty ("padPair", settings.padPair);
    o->setProperty ("masterDb", settings.masterDb);
    o->setProperty ("monoPerTrack", settings.monoPerTrack);
    o->setProperty ("monoLastOutput", settings.monoLastOutput);
    o->setProperty ("clickSubdivision", settings.clickSubdivision);
    o->setProperty ("clickSound", settings.clickSound);
    o->setProperty ("clickBaseChosen", true);
    o->setProperty ("clickAuto", settings.clickAuto);
    o->setProperty ("skin", settings.skin);
    o->setProperty ("librarySort", setlistPanel.sort());
    o->setProperty ("voiceOn", settings.voiceOn);
    o->setProperty ("voiceMic", settings.voiceMic);
    o->setProperty ("voicePedal", settings.voicePedal);
    o->setProperty ("voiceChannel", settings.voiceChannel);
    o->setProperty ("voiceSave", settings.voiceSave);
    o->setProperty ("zoom", settings.zoom);
    o->setProperty ("boldText", settings.boldText);
    o->setProperty ("clickAccentOn", settings.clickAccentOn);
    o->setProperty ("timelineHidden", settings.timelineHidden);
    o->setProperty ("midiClockOuts", settings.midiClockOuts.joinIntoString ("\n"));
    o->setProperty ("midiClockVirtual", settings.midiClockVirtual);
    o->setProperty ("midiClockOffsetMs", settings.midiClockOffsetMs);
    o->setProperty ("midiClockReceiverBuffer", settings.midiClockReceiverBuffer);
    o->setProperty ("surfaceId", settings.surfaceId);
    o->setProperty ("surfaceName", settings.surfaceName);
    o->setProperty ("pickUp", settings.pickUp);
    o->setProperty ("controls", controls.toVar());
    o->setProperty ("localCopies", settings.localCopies);
    o->setProperty ("lastBpm", settings.lastBpm);
    o->setProperty ("setlist", setlistPanel.currentSetlistId());
    o->setProperty ("song", currentSongId);
    o->setProperty ("lastFolder", lastFolder.getFullPathName());
    const juce::var v (o);
    const auto json = juce::JSON::toString (v, true);
    if (json != lastSavedSettings)
    {
        library.saveSettings (v);
        lastSavedSettings = json;
    }
}

#if PBC_FREE_PITCH
// The two built-in voices of the guide: extracted to the app data folder the first time, or when they change
static const char* const builtInVoices[] = { "Guida - Inglese", "Guida - Italiano" };

static juce::File builtInVoice (int which)
{
    const auto dir = Library::appDataFolder().getChildFile (builtInVoices[which]);
    dir.createDirectory();
    const int count = which == 0 ? VoiceEn::namedResourceListSize : VoiceIt::namedResourceListSize;
    for (int i = 0; i < count; ++i)
    {
        const auto* name = which == 0 ? VoiceEn::namedResourceList[i] : VoiceIt::namedResourceList[i];
        const auto file = dir.getChildFile (which == 0 ? VoiceEn::getNamedResourceOriginalFilename (name) : VoiceIt::getNamedResourceOriginalFilename (name));
        int size = 0;
        const char* data = which == 0 ? VoiceEn::getNamedResource (name, size) : VoiceIt::getNamedResource (name, size);
        if (data != nullptr && (! file.existsAsFile() || file.getSize() != size))
            file.replaceWithData (data, (size_t) size);
    }
    return dir;
}

static juce::File builtInGuideKit() { return builtInVoice (0); }

// 0: English, 1: Italian, 2: a folder of the user
int MainComponent::guideVoice() const
{
    const juce::File now (settings.guideKitFolder);
    for (int i = 0; i < 2; ++i) if (now == Library::appDataFolder().getChildFile (builtInVoices[i])) return i;
    return 2;
}

void MainComponent::setGuideVoice (int which)
{
    const auto folder = builtInVoice (juce::jlimit (0, 1, which));
    if (! engine.loadGuideKit (folder).ok) return;
    settings.guideKitFolder = folder.getFullPathName();
    saveAppSettings();
    mixer.rebuild();
}
#else
// The built-in English guide (female voice): extracted once to the app data folder.
static juce::File builtInGuideKit()
{
    const auto dir = Library::appDataFolder().getChildFile ("Guide - English Female");
    for (int i = 0; i < GuideKitData::namedResourceListSize; ++i)
    {
        const auto name = GuideKitData::namedResourceList[i];
        const auto file = dir.getChildFile (GuideKitData::getNamedResourceOriginalFilename (name));
        int size = 0;
        const char* data = GuideKitData::getNamedResource (name, size);
        if (data != nullptr && (! file.existsAsFile() || file.getSize() != size))
        {
            dir.createDirectory();
            file.replaceWithData (data, (size_t) size);
        }
    }
    return dir;
}
#endif

void MainComponent::loadAppSettings()
{
    const auto v = library.loadSettings();
    if (v.isObject())
    {
        auto get = [&] (const char* k, const juce::var& def) { return v.hasProperty (k) ? v[k] : def; };
        settings.ltcChannel = (int) get ("ltcChannel", settings.ltcChannel);
        settings.ltcRateIndex = (int) get ("ltcRateIndex", settings.ltcRateIndex);
        settings.clickAccent = (float) get ("clickAccent", settings.clickAccent);
        settings.clickQuarter = (float) get ("clickQuarter", settings.clickQuarter);
        settings.clickEighth = (float) get ("clickEighth", settings.clickEighth);
        settings.clickSixteenth = (float) get ("clickSixteenth", settings.clickSixteenth);
        settings.levellerOn = (bool) get ("levellerOn", settings.levellerOn);
        settings.levellerTarget = (float) get ("levellerTarget", settings.levellerTarget);
        settings.guideLanguage = get ("guideLanguage", settings.guideLanguage).toString();
        settings.guideKitFolder = get ("guideKitFolder", settings.guideKitFolder).toString();
        settings.guideChannel = (int) get ("guideChannel", settings.guideChannel);
        settings.clickSubdivision = juce::jlimit (0, 2, (int) get ("clickSubdivision", settings.clickSubdivision));
        settings.clickSound = juce::jlimit (0, pbc::clickSoundCount - 1, (int) get ("clickSound", settings.clickSound));
        settings.clickAuto = (bool) get ("clickAuto", settings.clickAuto);
        settings.skin = juce::jlimit (0, ui::skinCount - 1, (int) get ("skin", 0));
        ui::boldText = settings.boldText = (bool) get ("boldText", false);
        if (settings.skin != 0 || settings.boldText)
            setSkin (settings.skin);
        if (const int z = (int) get ("zoom", 100); z != 100 && zoomSteps().contains (z) && zoomFits (z)) // (another screen may be smaller)
            setZoom (z);
        if (! (bool) get ("clickBaseChosen", false))
            settings.clickSound = pbc::ClickBase; // the recorded click is the sound to start from (once: then it is your choice)
        setlistPanel.setSort ((int) get ("librarySort", 0));
        settings.surfaceId = get ("surfaceId", "").toString();
        settings.surfaceName = get ("surfaceName", "").toString();
        settings.pickUp = (bool) get ("pickUp", true);
        controls.fromVar (get ("controls", {}));
        surface.choose (settings.surfaceId, settings.surfaceName);
        settings.voiceOn = (bool) get ("voiceOn", false);
        settings.voiceMic = get ("voiceMic", "").toString();
        settings.voicePedal = get ("voicePedal", "").toString();
        settings.voiceChannel = (int) get ("voiceChannel", 0);
        settings.voiceSave = (bool) get ("voiceSave", false);
        settings.clickAccentOn = (bool) get ("clickAccentOn", settings.clickAccentOn);
        settings.timelineHidden = (bool) get ("timelineHidden", settings.timelineHidden);
        settings.midiClockOuts = juce::StringArray::fromLines (get ("midiClockOuts", juce::String()).toString());
        settings.midiClockOuts.removeEmptyStrings();
        settings.midiClockVirtual = (bool) get ("midiClockVirtual", settings.midiClockVirtual);
        settings.midiClockOffsetMs = (int) get ("midiClockOffsetMs", settings.midiClockOffsetMs);
        settings.localCopies = (bool) get ("localCopies", true);
        settings.midiClockReceiverBuffer = (int) get ("midiClockReceiverBuffer", settings.midiClockReceiverBuffer);
        applyClickLevels();
        engine.setGuideChannel (settings.guideChannel);
        settings.clickChannel = juce::jmax (0, (int) get ("clickChannel", settings.clickChannel));
        settings.padPair = juce::jmax (0, (int) get ("padPair", settings.padPair));
        settings.masterDb = juce::jlimit (-60.0f, 6.0f, (float) get ("masterDb", settings.masterDb));
        settings.monoPerTrack = (bool) get ("monoPerTrack", true);
        settings.monoLastOutput = (int) get ("monoLastOutput", 0);
        engine.setClickChannel (settings.clickChannel);
        engine.setPadOutputPair (settings.padPair);
        mixer.setMasterDb (settings.masterDb);
       #if PBC_FREE_PITCH
        if (juce::File (settings.guideKitFolder).getFileName() == "Guide - English Female") settings.guideKitFolder.clear(); // the voice of Sequenze
        if (const int v = guideVoice(); v < 2) builtInVoice (v); // the files of this version
       #endif
        if (settings.guideKitFolder.isNotEmpty())
            engine.loadGuideKit (juce::File (settings.guideKitFolder));
        settings.lastBpm = (double) get ("lastBpm", settings.lastBpm);
        settings.padFolder = get ("padFolder", juce::String()).toString();
        settings.padDefault = (int) get ("padDefault", settings.padDefault);
        scanPadFolder(); // before the song loads: it picks its pad from here
        const juce::File folder (get ("lastFolder", juce::String()).toString());
        if (folder.isDirectory()) lastFolder = folder;
        setlistPanel.selectSetlist (get ("setlist", juce::String()).toString());
        const auto song = get ("song", juce::String()).toString();
        if (library.findSong (song) != nullptr)
            loadSongById (song);
    }
    else
        setlistPanel.refresh();

    if (! engine.hasGuideKit())
    {
        const auto kit = builtInGuideKit();
        if (engine.loadGuideKit (kit).ok)
            settings.guideKitFolder = kit.getFullPathName();
        mixer.rebuild();
    }
}

juce::File MainComponent::audioStateFile()
{
    return Library::appDataFolder().getChildFile ("audio.xml");
}

void MainComponent::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (auto xml = deviceManager.createStateXml()) // remember the card for the next launch
        xml->writeTo (audioStateFile());
    applyOutputs();
    mixer.rebuild(); // card or channel count changed: refresh the output selectors
}

void MainComponent::afterSongLoaded (const juce::String&, bool ok, bool)
{
    juce::ignoreUnused (ok);
    applyLtcSettings();
    applyClickLevels();
    engine.setLeveller (settings.levellerOn, settings.levellerTarget, settings.levellerCeiling);
    timeline.setStemPeaks ({});
    timeline.songChanged();
    sectionBar.songChanged();
    mixer.rebuild();
    applySongPad();
    repaint();
}

void MainComponent::startPeaks (const pbc::Song& song)
{
    juce::StringArray paths;
    std::vector<int> trackIndexes;
    for (size_t i = 0; i < song.tracks.size(); ++i)
        if (song.tracks[i].active)
        {
            juce::String path (song.fileForTrack (i));
            if (! juce::File::isAbsolutePath (path))
                path = lastFolder.getChildFile (path).getFullPathName();
            paths.add (path);
            trackIndexes.push_back ((int) i);
        }

    const int serial = songSerial;

    juce::Component::SafePointer<MainComponent> safe (this);
    auto show = [safe, trackIndexes, serial] (StemPeaks data, std::vector<StemLoudness> loud)
    {
        juce::MessageManager::callAsync ([safe, data = std::move (data), loud = std::move (loud), trackIndexes, serial]() mutable
        {
            if (safe == nullptr || safe->songSerial != serial)
                return;
            for (size_t k = 0; k < loud.size() && k < trackIndexes.size(); ++k)
                if (data[k] != nullptr)
                    safe->engine.setTrackLoudness (trackIndexes[k], loud[k].lufs, loud[k].truePeak);
            safe->mixer.refreshLabels();
            safe->timeline.updateStemPeaks (std::move (data));
        });
    };
    peakBuilder = std::make_unique<PeakBuilder> (paths, [show] (StemPeaks d, std::vector<StemLoudness> l) { show (std::move (d), std::move (l)); },
                                                 AudioEngine::cacheFolder);
    peakBuilder->onProgress = [show] (StemPeaks d, std::vector<StemLoudness> l) { show (std::move (d), std::move (l)); };
    peakBuilder->startThread (juce::Thread::Priority::low);
}

void MainComponent::applyLeveller()
{
    engine.setLeveller (settings.levellerOn, settings.levellerTarget, settings.levellerCeiling);
    mixer.refreshLabels();
}

// ---------------------------------------------------------------------------------------------
// Key versions
// ---------------------------------------------------------------------------------------------

juce::File MainComponent::transposeCacheFolder()
{
    return Library::appDataFolder().getChildFile ("Trasposte");
}

Transition MainComponent::currentTransition (juce::String& nextId) const
{
    nextId.clear();
    auto* sl = const_cast<Library&> (library).findSetlist (setlistPanel.currentSetlistId());
    if (sl == nullptr || ! sl->songIds.contains (currentSongId))
        return {};
    nextId = setlistPanel.nextSongInSetlist (currentSongId, 1);
    return sl->transitionAfter (currentSongId);
}

void MainComponent::retireDeck()
{
    if (nextDeck != nullptr)
    {
        engine.disarmStart();
        nextDeck->disarmStart();
        if (nextDeck->isPlaying())
            nextDeck->stop();
        retiringDecks.push_back ({ juce::Time::getMillisecondCounter(), std::move (nextDeck) });
    }
    deckPhase = DeckPhase::Idle;
    deckTrigger = -2;
    handoverAt = -1;
}

void MainComponent::updateTransitions()
{
    const auto now = juce::Time::getMillisecondCounter();
    retiringDecks.erase (std::remove_if (retiringDecks.begin(), retiringDecks.end(),
                                         [now] (const auto& d) { return now - d.first > 2000; }), // off the device for sure
                         retiringDecks.end());
    if (nextDeck != nullptr)
        nextDeck->housekeeping(); // its own arrangement jumps and ends

    juce::String nextId;
    const auto tr = currentTransition (nextId);
    const bool linked = nextId.isNotEmpty() && library.findSong (nextId) != nullptr
                     && (tr.mode == TransitionMode::AutoLink || tr.mode == TransitionMode::Overlap || tr.mode == TransitionMode::Crossfade);

    // the song ended by itself
    if (engine.naturalEndCount() != lastNaturalEnds)
    {
        lastNaturalEnds = engine.naturalEndCount();
        if (! tr.continuePad && padButton.isOn())
        {
            engine.setPadPlaying (false);
            padButton.setOn (false);
        }
        if (deckPhase == DeckPhase::Idle && tr.mode == TransitionMode::CueNext && nextId.isNotEmpty())
            loadSongById (nextId); // ready to start
    }

    switch (deckPhase)
    {
        case DeckPhase::Idle:
        {
            if (! linked || deckFailedFor == currentSongId + ">" + nextId)
                break;
            // load the next song on the second engine, now that this one is in place
            auto ns = library.findSong (nextId)->song;
            if (const auto* sl = library.findSetlist (setlistPanel.currentSetlistId()); sl != nullptr && sl->keyOf (nextId).isNotEmpty())
                if (const int v = pbc::versionForCode (ns, sl->keyOf (nextId).toStdString()); v != -2) ns.activeVersion = v;
            if (settings.monoPerTrack) ns.spreadOutputs (outputsForTracks());
            if (! ns.isEmpty())
            {
                if (deckOpening == nullptr || deckOpening->id != nextId || deckOpening->version != ns.activeVersion) deckOpening = openFiles (nextId, ns);
                if (! deckOpening->done.wait (0)) break; // in a moment
            }
            const auto opened = std::move (deckOpening);
            auto deck = std::make_unique<AudioEngine> (deviceManager);
            deck->copySettingsFrom (engine);
            const auto r = deck->loadSong (ns, lastFolder);
            if (! r.ok)
            {
                deckFailedFor = currentSongId + ">" + nextId; // don't try again until something changes
                transientStatus = "Prossima canzone non trovata";
                retiringDecks.push_back ({ juce::Time::getMillisecondCounter(), std::move (deck) });
                break;
            }
            deckFailedFor.clear();
            deck->setClickEnabled (ns.clickEnabledByDefault());
            deck->setClickGainDb (ns.clickGainDb);
            deck->setGuideGainDb (ns.guideGainDb);
            deck->setGuideMuted (ns.guideMuted);
            nextDeck = std::move (deck);
            deckFromId = currentSongId;
            deckSongId = nextId;
            deckMode = (int) tr.mode;
            deckStarts = nextDeck->startsFiredCount();
            deckTrigger = -2;
            deckPhase = DeckPhase::Ready;
            break;
        }
        case DeckPhase::Ready:
        {
            if (! linked || deckFromId != currentSongId || deckSongId != nextId || deckMode != (int) tr.mode)
            {
                retireDeck(); // the setlist or the transition changed
                break;
            }
            // where the next song starts: the end of this one, or the start of its last part
            const auto& bl = engine.playBlocks();
            if (bl.empty()) break;
            const int last = (int) bl.size() - 1;
            int64_t at; bool allowPrev = false;
            if (tr.mode == TransitionMode::AutoLink)
                at = engine.songEndSample();
            else
            {
                at = bl.back().start;
                allowPrev = last > 0 && bl[(size_t) last - 1].end == bl.back().start;
            }
            if (at != deckTrigger)
            {
                deckTrigger = at;
                nextDeck->armStartWith (&engine, at, last, allowPrev);
            }
            if (nextDeck->startsFiredCount() != deckStarts) // it started
            {
                deckStarts = nextDeck->startsFiredCount();
                deckPhase = DeckPhase::Playing;
                if (tr.mode == TransitionMode::Crossfade && engine.isPlaying())
                    engine.fadeOutAndStop (4.0 * 60.0 * engine.getSong().tempo.beatsPerBar() / juce::jmax (30.0, engine.getSong().tempo.initialBpm()));
            }
            break;
        }
        case DeckPhase::Playing:
        {
            if (! nextDeck->isPlaying()) { retireDeck(); break; } // stopped meanwhile
            if (engine.isPlaying())
                break; // the old song still sounding (overlap, fade)
            // the old song is over: the main engine takes the new song, then takes over on the exact sample
            if (! tr.continuePad && padButton.isOn() && engine.naturalEndCount() == lastNaturalEnds)
            {
                engine.setPadPlaying (false);
                padButton.setOn (false);
            }
            if (currentSongId != deckSongId)
                loadSongById (deckSongId);
            if (currentSongId != deckSongId)
            {
                if (opening == nullptr || opening->id != deckSongId) retireDeck(); // (else its files are being opened: it goes on where it is)
                break;
            }
            const int k = nextDeck->currentBlock();
            const auto& bl = nextDeck->playBlocks();
            const int64_t hand = nextDeck->positionNow() + (int64_t) (1.0 * engine.getSampleRate());
            if (k < 0 || k >= (int) bl.size() || hand > bl[(size_t) k].end - (int64_t) (0.3 * engine.getSampleRate()))
                break; // too close to a jump of the arrangement: try again in a moment
            engine.locateBlock (k);
            engine.locate (hand);
            mainStarts = engine.startsFiredCount();
            nextDeck->setForcedStop (hand);
            engine.armStartWith (nextDeck.get(), hand, k, false);
            handoverAt = hand;
            handoverBlock = k;
            deckPhase = DeckPhase::Handover;
            break;
        }
        case DeckPhase::Handover:
        {
            if (engine.startsFiredCount() != mainStarts) // taken over: the second engine goes
            {
                nextDeck->setForcedStop (-1);
                retireDeck();
                break;
            }
            if (! nextDeck->isPlaying() && ! engine.isPlaying()) { retireDeck(); break; }
            // it jumped past the agreed sample (arrangement): agree on another one
            if (nextDeck->currentBlock() != handoverBlock || nextDeck->positionNow() > handoverAt + (int64_t) (0.2 * engine.getSampleRate()))
            {
                engine.disarmStart();
                nextDeck->setForcedStop (-1);
                deckPhase = DeckPhase::Playing;
            }
            break;
        }
    }
}

void MainComponent::askRenameTrack (int index)
{
    if (index < 0 || index >= engine.numStems())
        return;
    auto* w = new ui::Dialog ("Rinomina traccia", {}, this);
    w->addTextEditor ("name", engine.stemName (index));
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, index] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const auto name = w->getTextEditorContents ("name").trim();
        if (name.isEmpty()) return;
        safe->engine.setStemName (index, name);
        safe->mixer.rebuild();
        safe->timeline.repaint();
        safe->syncCurrentSong();
    }), true);
}

// ---------------------------------------------------------------------------------------------
// More tracks in the song that is open: its parts, grid and levels stay
// ---------------------------------------------------------------------------------------------
bool MainComponent::canAddTracks() const
{
    return currentSongId.isNotEmpty() && ! engine.getSong().isEmpty() && ! engine.isPlaying() && ! deckAudible();
}

void MainComponent::chooseTracksToAdd()
{
    chooser = std::make_unique<juce::FileChooser> ("Scegli le tracce da aggiungere", lastFolder, audioPatterns);
    juce::Component::SafePointer<MainComponent> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                          [safe, id = currentSongId] (const juce::FileChooser& fc)
    {
        if (safe != nullptr && ! fc.getResults().isEmpty()) safe->askAddTracks (id, fc.getResults());
    });
}

// Files dropped with a song open: into it, or a song of their own?
void MainComponent::askAddOrNew (const juce::Array<juce::File>& files)
{
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::NoIcon)
                       .withTitle (files.size() == 1 ? juce::String ("Una traccia") : juce::String (files.size()) + " tracce")
                       .withButton ("Aggiungi a " + juce::String (engine.getSong().title)).withButton ("Canzone nuova").withButton ("Annulla")
                       .withAssociatedComponent (this);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showAsync (options, [safe, files, id = currentSongId] (int r)
    {
        if (safe == nullptr) return;
        if (r == 1) safe->askAddTracks (id, files);
        else if (r == 2) safe->askSongDetails (files);
    });
}

void MainComponent::askAddTracks (const juce::String& songId, const juce::Array<juce::File>& files)
{
    if (songId != currentSongId) return;
    const auto& song = engine.getSong();
    bool imported = false, tuned = false;
    for (const auto& v : song.versions) imported |= ! v.generated;
    for (const auto& f : files) tuned |= pbc::roleIsTransposed (pbc::guessTrackRole (f.getFileNameWithoutExtension().toStdString()));
    if (! imported || ! tuned) { addTracks (files); return; }
    // a key that came with its own files has none for these
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::NoIcon, "Attento alle tonalita'",
        "Nelle tonalita' importate queste tracce suonano come sono.", "Aggiungi", "Annulla", this,
        juce::ModalCallbackFunction::create ([safe, songId, files] (int ok) { if (safe != nullptr && ok != 0 && safe->currentSongId == songId) safe->addTracks (files); }));
}

void MainComponent::addTracks (const juce::Array<juce::File>& files)
{
    if (! canAddTracks()) { transientStatus = "Ferma la riproduzione"; return; }
    if (transposer != nullptr && transposeSongId == currentSongId) { transientStatus = "Aspetta che la tonalita' sia pronta"; return; }
    const auto before = engine.getSong();
    auto song = before;
    auto hasRole = [&before] (int role) { return std::any_of (before.tracks.begin(), before.tracks.end(), [role] (const pbc::Track& t) { return t.active && t.role == role; }); };
    int added = 0, there = 0, unreadable = 0;
    bool second = false, tuned = false, otherLength = false;
    for (const auto& f : files)
    {
        auto t = trackFromFile (f);
        if (std::any_of (song.tracks.begin(), song.tracks.end(), [&t] (const pbc::Track& x) { return x.file == t.file; })) { ++there; continue; }
        const auto r = disk::openReader (f);
        if (r == nullptr || r->lengthInSamples <= 0) { ++unreadable; continue; }
        const double seconds = (double) r->lengthInSamples / r->sampleRate;
        otherLength |= std::abs (seconds - before.lengthSeconds) > 1.0;
        song.lengthSeconds = juce::jmax (song.lengthSeconds, seconds);
        if ((t.role == (int) pbc::TrackRole::Click || t.role == (int) pbc::TrackRole::Guide) && hasRole (t.role)) { t.muted = true; second = true; } // never two clicks at once
        tuned |= pbc::roleIsTransposed ((pbc::TrackRole) t.role);
        for (auto& v : song.versions)
        {
            v.files.resize (song.tracks.size());
            v.files.emplace_back(); // no file of its own: the original
        }
        song.tracks.push_back (t);
        ++added;
    }
    if (added == 0)
    {
        transientStatus = there > 0 ? "Queste tracce ci sono gia'" : "Nessun file audio leggibile";
        return;
    }
    // the keys made by the app are made again, with the new tracks in
    std::vector<std::pair<int, bool>> again;
    if (tuned)
    {
        const int active = song.activeVersion;
        std::vector<pbc::KeyVersion> kept;
        int now = -1;
        for (int i = 0; i < (int) song.versions.size(); ++i)
        {
            if (song.versions[(size_t) i].generated) { again.push_back ({ song.versions[(size_t) i].semitones, i == active }); continue; }
            if (i == active) now = (int) kept.size();
            kept.push_back (song.versions[(size_t) i]);
        }
        song.versions = kept;
        song.activeVersion = now;
    }
    if (settings.monoPerTrack) song.spreadOutputs (outputsForTracks());
    engine.songForEditing() = song;
    juce::String text = added == 1 ? juce::String ("Una traccia aggiunta") : juce::String (added) + " tracce aggiunte";
    if (second) text << ". Click e guida doppi: messi in muto";
    if (otherLength) text << ". Durata diversa: controlla che siano a tempo";
    if (unreadable > 0) text << ". Non leggibili: " << unreadable;
    reloadCurrentSong (text);
    syncCurrentSong();
    for (const auto& [semitones, use] : again) transpose (currentSongId, semitones, use);
}

void MainComponent::askRemoveTrack (int index)
{
    const auto& song = engine.getSong();
    index = engine.stemTrackIndex (index); // the strip's number -> the track in the song
    if (engine.isPlaying() || index < 0 || (size_t) index >= song.tracks.size())
        return;
    const juce::String name (song.tracks[(size_t) index].name);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Rimuovere \"" + name + "\"?",
        "Cmd+Z per annullare.",
        "Rimuovi", "Annulla", this,
        juce::ModalCallbackFunction::create ([safe, index, name] (int ok)
        {
            if (safe == nullptr || ok == 0 || safe->engine.isPlaying())
                return;
            if (safe->engine.songForEditing().removeTrack (index))
            {
                safe->reloadCurrentSong ("\"" + name + "\" rimossa dal brano");
                safe->syncCurrentSong();
            }
        }));
}

void MainComponent::reloadCurrentSong (const juce::String& message)
{
    const auto song = engine.getSong();
    peakBuilder.reset();
    const auto result = engine.loadSong (song, lastFolder);
    ++songSerial;
    afterSongLoaded (result.message, result.ok, song.isEmpty());
    transientStatus = message.isNotEmpty() ? message : result.message;
    if (result.ok && ! song.isEmpty())
        startPeaks (engine.getSong());
}

bool MainComponent::selectKeyVersion (int versionIndex)
{
    if (versionIndex >= (int) engine.getSong().versions.size())
        return false;
    syncCurrentSong();
    rememberKey (currentSongId, juce::String (pbc::keyCode (engine.getSong(), versionIndex)));
    if (engine.isPlaying())
    {
        pendingKeyVersion = versionIndex; // never swap the audio under a live song
        transientStatus = "La tonalita' cambia quando fermi la riproduzione";
        return false;
    }
    pendingKeyVersion = -2;
    auto& song = engine.songForEditing();
    if (song.activeVersion == versionIndex)
        return true;
    song.activeVersion = versionIndex;
    reloadCurrentSong ("Tonalita': " + juce::String (song.currentKey()));
    return true;
}

void MainComponent::addKeyVersionFromFiles()
{
    if (engine.getSong().isEmpty())
        return;
    chooser = std::make_unique<juce::FileChooser> ("Scegli le tracce nell'altra tonalita'", lastFolder,
                                                   "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a");
    const int chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                           | juce::FileBrowserComponent::canSelectMultipleItems;
    juce::Component::SafePointer<MainComponent> safe (this);
    chooser->launchAsync (chooserFlags, [safe] (const juce::FileChooser& fc)
    {
        if (safe == nullptr || fc.getResults().isEmpty())
            return;
        const auto files = fc.getResults();

        auto* w = new ui::Dialog ("Tonalita' dei file", {}, safe.getComponent());
        w->addTextEditor ("key", "", "Tonalita'");
        w->addButton ("Aggiungi", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, files] (int r)
        {
            const auto key = w->getTextEditorContents ("key").trim();
            if (safe == nullptr || r != 1 || key.isEmpty())
                return;

            auto& song = safe->engine.songForEditing();
            std::vector<std::string> trackNames, fileNames;
            for (const auto& t : song.tracks) trackNames.push_back (t.name);
            for (const auto& f : files) fileNames.push_back (f.getFileName().toStdString());
            const auto match = pbc::matchFilesToTracks (trackNames, fileNames);

            pbc::KeyVersion v;
            v.key = key.toStdString();
            juce::StringArray missing;
            for (size_t i = 0; i < song.tracks.size(); ++i)
            {
                v.files.push_back (match[i] >= 0 ? files[match[i]].getFullPathName().toStdString() : std::string());
                if (match[i] < 0 && song.tracks[i].active && pbc::roleIsTransposed ((pbc::TrackRole) song.tracks[i].role))
                    missing.add (juce::String (song.tracks[i].name));
            }
            song.versions.push_back (v);
            safe->transientStatus = "Aggiunta la tonalita' " + key
                + (missing.isEmpty() ? juce::String() : " - mancano (useranno l'originale): " + missing.joinIntoString (", "));
            safe->repaint();
        }), true);
    });
}

bool MainComponent::cacheUsedElsewhere (const std::string& folder, const juce::String& songId) const
{
    for (const auto& ls : library.songs())
        if (ls.id != songId)
            for (const auto& v : ls.song.versions)
                if (v.generated && v.cacheFolder == folder) return true;
    return false;
}

#if PBC_FREE_PITCH
juce::MemoryBlock MainComponent::codeKey()
{
    juce::MemoryBlock k;
    const juce::String text = juce::SystemStats::getEnvironmentVariable ("SEQUENZE_CHIAVE_PROVA", {});
    k.fromBase64Encoding (sequenzePublicKey[0] != 0 ? juce::String (sequenzePublicKey) : text); // (the second only while there is no real one: tests)
    return k;
}

bool MainComponent::mayPlay()
{
    if (! codeNeeded() || pass.canPlay()) return true;
    askCode();
    return false;
}

void MainComponent::askCode (const juce::String& wrong)
{
    const auto why = wrong.isNotEmpty() ? wrong : pass.state() == permit::Pass::Expired ? "La prova di " + pass.code().name + " e' finita. Canzoni e scalette restano."
                   : pass.state() == permit::Pass::Blocked ? juce::String ("Questo codice non e' piu' attivo.")
                   : pass.state() == permit::Pass::Valid ? "Attivo fino al " + juce::Time ((juce::int64) pass.lastDay() * 86400000 + 43200000).formatted ("%d/%m/%Y")
                                                         : juce::String ("Incolla il codice che hai ricevuto.");
    auto* w = new ui::Dialog ("Codice", why, this);
    w->addTextEditor ("codice", {}, "Codice");
    w->addButton ("Attiva", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Dopo", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<MainComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
    {
        const auto text = w->getTextEditorContents ("codice");
        if (safe == nullptr || r != 1) return;
        if (const auto no = safe->pass.enter (text, permit::today()); no.isNotEmpty())
        {
            juce::MessageManager::callAsync ([safe, no] { if (safe != nullptr) safe->askCode (no); });
            return;
        }
        safe->transientStatus = safe->pass.canPlay() ? "Ciao " + safe->pass.code().name + ", ancora " + juce::String (safe->pass.daysLeft()) + " giorni" : juce::String ("Codice scaduto");
        safe->openShelf();
    }), true);
}

void MainComponent::openShelf()
{
    shelf.reset();
    if (! pass.code().cloud()) return;
    shelf = std::make_unique<Shelf> (pass.code().keyId, pass.code().key, pass.code().gigabytes, library.rootFolder().getChildFile ("Copertine"), library.rootFolder().getChildFile ("Cloud"));
    shelf->onSong = [this] (juce::File f) { addFromCloud (f); };
    shelf->onSetlist = [this] (juce::String n, juce::var v) { setlistFromCloud (n, v); };
    shelf->onAccess = [this] (bool ok) { pass.setBlocked (! ok); };
    shelf->look();
}

// In the library, not on the stage: something else may be playing
void MainComponent::addFromCloud (const juce::File& f)
{
    auto song = songinfo::fromSidecar (library, f);
    if (! song.has_value()) return;
    for (const auto& s : library.songs())
        if (! s.song.tracks.empty() && ! song->tracks.empty() && s.song.tracks[0].file == song->tracks[0].file)
        {
            if (s.id == currentSongId) { transientStatus = "Riapri il brano per vedere la versione del cloud"; return; }
            song->ltcStart = s.song.ltcStart;
            library.updateSong (s.id, *song);
            setlistPanel.refresh();
            return;
        }
    library.addSong (*song);
    setlistPanel.refresh();
}

void MainComponent::setlistToCloud()
{
    const auto* sl = library.findSetlist (setlistPanel.currentSetlistId());
    if (sl == nullptr || shelf == nullptr) return;
    const auto there = shelf->state();
    juce::Array<juce::var> songs;
    for (const auto& id : sl->songIds)
    {
        const auto* s = songOf (id);
        if (s == nullptr) continue;
        auto* o = new juce::DynamicObject();
        const auto title = Shelf::nameFor (*s);
        o->setProperty ("title", title);
        o->setProperty ("key", sl->keyOf (id).startsWithChar ('t') ? sl->keyOf (id) : juce::String());
        o->setProperty ("mode", (int) sl->transitionAfter (id).mode);
        o->setProperty ("pad", sl->transitionAfter (id).continuePad);
        if (s->isEmpty()) o->setProperty ("song", Library::songToVar (*s)); // no files: all of it is here
        songs.add (juce::var (o));
        const bool known = std::any_of (there.songs.begin(), there.songs.end(), [&] (const Shelf::Entry& e) { return e.title == title; });
        if (! s->isEmpty() && ! known) shelf->send (*s);
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("songs", songs);
    shelf->sendSetlist (sl->name, juce::JSON::toString (juce::var (o)));
}

void MainComponent::setlistFromCloud (const juce::String& name, const juce::var& v)
{
    const auto* songs = v["songs"].getArray();
    if (songs == nullptr) return;
    juce::String id;
    for (const auto& s : library.setlists()) if (s.name == name) id = s.id;
    if (id.isEmpty()) id = library.addSetlist (name);
    auto* sl = library.findSetlist (id);
    if (sl == nullptr) return;
    sl->songIds.clear(); sl->keys.clear(); sl->transitions.clear();
    int missing = 0;
    for (const auto& x : *songs)
    {
        const auto title = x["title"].toString();
        juce::String found;
        const auto folder = shelf != nullptr ? shelf->fileOf (title).getParentDirectory() : juce::File();
        for (const auto& s : library.songs())
            if (! s.song.tracks.empty() && juce::File (juce::String (s.song.tracks[0].file)).isAChildOf (folder)) { found = s.id; break; }
        if (found.isEmpty())
            for (const auto& s : library.songs()) if (Shelf::nameFor (s.song) == title) { found = s.id; break; }
        if (found.isEmpty() && x["song"].isObject()) { found = library.addSong (Library::songFromVar (x["song"])); sl = library.findSetlist (id); }
        if (found.isEmpty() || sl == nullptr) { ++missing; continue; }
        sl->songIds.add (found);
        if (x["key"].toString().isNotEmpty()) sl->keys[found] = x["key"].toString();
        sl->transitions[found] = { (TransitionMode) juce::jlimit (0, 5, (int) x["mode"]), (bool) x["pad"] };
    }
    library.saveSetlist (*sl);
    setlistPanel.selectSetlist (id);
    prepareMissingKeys();
    transientStatus = missing == 0 ? name + ": pronta" : juce::String (missing) + " brani non sono nel cloud";
}

// The keys chosen in this setlist when it was in Sequenze: made again here, with this engine
void MainComponent::prepareMissingKeys()
{
    const auto* sl = library.findSetlist (setlistPanel.currentSetlistId());
    if (sl == nullptr) return;
    std::vector<std::pair<juce::String, int>> missing;
    for (const auto& id : sl->songIds)
    {
        const auto code = sl->keyOf (id);
        const auto* s = songOf (id);
        if (! code.startsWithChar ('t') || s == nullptr || s->isEmpty() || pbc::versionForCode (*s, code.toStdString()) >= 0) continue;
        bool here = true; // a disk that is not connected: another time
        for (const auto& t : s->tracks)
            if (const juce::String path (t.file); t.active && path.isNotEmpty()) here = here && juce::File::isAbsolutePath (path) && juce::File (path).existsAsFile();
        if (here) missing.push_back ({ id, std::atoi (code.substring (1).toRawUTF8()) });
    }
    for (const auto& [id, semitones] : missing) transpose (id, semitones, true);
}
#endif

void MainComponent::transpose (const juce::String& songId, int semitones, bool use)
{
    const auto* found = songOf (songId);
    if (found == nullptr || found->isEmpty() || semitones == 0)
        return;
    const auto& song = *found;
    if (const int ready = pbc::versionForCode (song, pbc::transposedCode (semitones)); ready >= 0)
    {
        if (use) chooseKey (songId, ready);
        else transientStatus = "Questa versione esiste gia'";
        return;
    }
    if (use) rememberKey (songId, juce::String (pbc::transposedCode (semitones))); // chosen now, played as soon as it is ready
    if (transposer != nullptr)
    {
        if (songId == transposeSongId && semitones == transposeSemitones) { transposeUse |= use; return; }
        for (auto& w : transposeQueue)
            if (w.songId == songId && w.semitones == semitones) { w.use |= use; return; }
        transposeQueue.push_back ({ songId, semitones, use });
        return;
    }

    const auto keyName = song.key.empty() ? juce::String (semitones > 0 ? "+" : "") + juce::String (semitones)
                                          : juce::String (pbc::transposeKeyName (song.key, semitones));
    const auto folderName = juce::File::createLegalFileName (juce::String (song.title) + " [" + (semitones > 0 ? "+" : "") + juce::String (semitones) + "]");
    auto folder = transposeCacheFolder().getChildFile (folderName);
    for (int n = 2; cacheUsedElsewhere (folder.getFullPathName().toStdString(), songId); ++n) // another song with this title
        folder = transposeCacheFolder().getChildFile (folderName + " " + juce::String (n));

    Transposer::Job job;
    job.semitones = semitones;
    job.outFolder = folder;
    for (const auto& t : song.tracks)
    {
        const auto role = (pbc::TrackRole) t.role;
        juce::File in;
        if (t.active && pbc::roleIsTransposed (role))
        {
            const juce::String path (t.file); // always from the original recording
            in = juce::File::isAbsolutePath (path) ? juce::File (path) : lastFolder.getChildFile (path);
        }
        job.inputs.add (in);
        job.formants.add (role == pbc::TrackRole::Vocals);
        job.outputNames.add (juce::String (t.name));
    }

    const int serial = songSerial;
    transposeSongId = songId;
    transposeSemitones = semitones;
    transposeUse = use;
    juce::Component::SafePointer<MainComponent> safe (this);
    transposeLabel = juce::String (song.title) + " in " + keyName;
    transposer = std::make_unique<Transposer> (job, [safe, serial, semitones, folder] (bool ok, juce::String msg, juce::StringArray outs)
    {
        juce::MessageManager::callAsync ([safe, ok, msg, outs, serial, semitones, folder]
        {
            if (safe != nullptr)
                safe->finishTranspose (ok, msg, outs, serial, semitones, folder);
        });
    });
    transposer->startThread (juce::Thread::Priority::low); // never competes with the audio
}

void MainComponent::finishTranspose (bool ok, const juce::String& message, const juce::StringArray& outputs,
                                     int serial, int semitones, const juce::File& folder)
{
    transposer.reset();
    transposeLabel.clear();
    if (! ok)
    {
        if (transposeUse) forgetWanted (transposeSongId, semitones);
        transientStatus = message;
        return;
    }
    juce::ignoreUnused (serial);
    // the song may have been changed meanwhile: the version goes to the song it was made from
    pbc::Song* target = nullptr;
    pbc::Song librarySong;
    if (transposeSongId == currentSongId)
        target = &engine.songForEditing();
    else if (auto* ls = library.findSong (transposeSongId))
    {
        librarySong = ls->song;
        target = &librarySong;
    }
    if (target == nullptr)
    {
        folder.deleteRecursively();
        return;
    }
    auto& song = *target;
    pbc::KeyVersion v;
    v.key = song.key.empty() ? std::string ((semitones > 0 ? "+" : "") + std::to_string (semitones))
                             : pbc::transposeKeyName (song.key, semitones);
    v.semitones = semitones;
    v.generated = true;
    v.cacheFolder = folder.getFullPathName().toStdString();
    for (const auto& o : outputs)
        v.files.push_back (o.toStdString());
    song.versions.push_back (v);
    const int made = (int) song.versions.size() - 1;
    transientStatus = juce::String (song.title) + " in " + juce::String (v.key) + ": pronta";
    if (target == &librarySong)
    {
        if (transposeUse) librarySong.activeVersion = made;
        library.updateSong (transposeSongId, librarySong);
        if (transposeSongId == deckSongId && ! deckAudible()) retireDeck();
        setlistPanel.refresh();
    }
    else
    {
        syncCurrentSong();
        // still the one that is wanted here (another key may have been chosen meanwhile)
        const auto* sl = library.findSetlist (setlistPanel.currentSetlistId());
        const auto wanted = sl != nullptr ? sl->keyOf (currentSongId) : juce::String();
        if (transposeUse && (wanted.isEmpty() || wanted == juce::String (pbc::transposedCode (semitones))))
            selectKeyVersion (made); // while playing: as soon as it stops
    }
}

void MainComponent::deleteGeneratedVersions()
{
    if (engine.isPlaying())
    {
        transientStatus = "Ferma la riproduzione prima di eliminare le versioni";
        return;
    }
    transposer.reset(); // cancels a running render (its folder is removed)
    transposeQueue.clear();

    auto& song = engine.songForEditing();
    const bool activeWasGenerated = song.activeVersion >= 0 && song.versions[(size_t) song.activeVersion].generated;
    std::vector<pbc::KeyVersion> kept;
    int newActive = -1, removed = 0;
    for (size_t i = 0; i < song.versions.size(); ++i)
    {
        if (song.versions[i].generated)
        {
            if (! cacheUsedElsewhere (song.versions[i].cacheFolder, currentSongId))
                juce::File (juce::String (song.versions[i].cacheFolder)).deleteRecursively();
            ++removed;
            continue;
        }
        if ((int) i == song.activeVersion) newActive = (int) kept.size();
        kept.push_back (song.versions[i]);
    }
    song.versions = kept;
    song.activeVersion = newActive;
    const auto msg = juce::String (removed) + " versioni trasposte eliminate";
    if (activeWasGenerated)
        reloadCurrentSong (msg);
    else
        transientStatus = msg;
}

void MainComponent::applyTempo (double bpm, double firstBarSeconds)
{
    if (engine.isPlaying())
        return;
    auto& song = engine.songForEditing();
    if (std::abs (bpm - song.tempo.initialBpm()) > 1e-6 && ! song.isEmpty()) // the parts stay where they are in the audio
    {
        auto t = song.tempo;
        t.setInitialBpm (bpm);
        song.regrid (t);
    }
    song.tempo.setInitialBpm (bpm);
    song.tempo.setFirstBarSeconds (firstBarSeconds);
    song.fitSectionsToAudio();
    engine.notifyStructureChanged();
    timeline.songChanged();
    sectionBar.songChanged();
    repaint();
}

void MainComponent::applyLtcSettings()
{
    static const pbc::LtcRate rates[] = { pbc::LtcRate::Fps24, pbc::LtcRate::Fps25,
                                          pbc::LtcRate::Fps2997Drop, pbc::LtcRate::Fps30 };
    engine.setLtc (settings.ltcChannel, rates[juce::jlimit (0, 3, settings.ltcRateIndex)], 0.5f);
}

void MainComponent::applyClickLevels()
{
    // 1/8 and 1/16 add the subdivisions (at their own level if set in the settings, else a softer default)
    const int sub = settings.clickSubdivision;
    const float eighth = sub >= 1 ? (settings.clickEighth > 0.0f ? settings.clickEighth : 0.5f) : 0.0f;
    const float sixteenth = sub >= 2 ? (settings.clickSixteenth > 0.0f ? settings.clickSixteenth : 0.35f) : 0.0f;
    engine.setClickLevels (settings.clickAccent, settings.clickQuarter, eighth, sixteenth);
    engine.setClickSound (settings.clickSound);
    engine.setClickAuto (settings.clickAuto);
    engine.setClickAccentOn (settings.clickAccentOn);
}

void MainComponent::showClickOptions (juce::Component& target)
{
    juce::PopupMenu sounds;
    for (int i : pbc::clickSoundMenuOrder)
        sounds.addItem (10 + i, pbc::clickSoundName (i), true, settings.clickSound == i);

    juce::PopupMenu m;
    m.addSectionHeader ("Click");
    m.addSubMenu ("Suono: " + juce::String (pbc::clickSoundName (settings.clickSound)), sounds);
    m.addItem (2, "Accento sul primo battito", true, settings.clickAccentOn);
    m.addItem (3, "Tace dove suona il click della base", true, settings.clickAuto);
    m.addSeparator();
    m.addSectionHeader ("Suddivisione");
    m.addItem (20, "1/4", true, settings.clickSubdivision == 0);
    m.addItem (21, "1/8", true, settings.clickSubdivision == 1);
    m.addItem (22, "1/16", true, settings.clickSubdivision == 2);

    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& st = safe->settings;
        if (r >= 10 && r < 10 + pbc::clickSoundCount) st.clickSound = r - 10;
        else if (r == 2) st.clickAccentOn = ! st.clickAccentOn;
        else if (r == 3) st.clickAuto = ! st.clickAuto;
        else if (r >= 20 && r <= 22) st.clickSubdivision = r - 20;
        safe->applyClickLevels();
        safe->saveAppSettings();
    });
}

// ---------------------------------------------------------------------------------------------
// Pads by key
// ---------------------------------------------------------------------------------------------

static const char* const padKeyNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

static bool isAudioFile (const juce::File& f)
{
    return f.hasFileExtension ("wav;mp3;aif;aiff;flac;m4a;ogg");
}

// One folder per key, the same numbered sounds in each. (Any thread.)
static MainComponent::PadSounds readPadFolder (const juce::File& root)
{
    MainComponent::PadSounds found;
    if (! root.isDirectory()) return found;
    for (const auto& dir : root.findChildFiles (juce::File::findDirectories, false))
    {
        bool minor = false;
        const int pitch = pbc::keyPitchClass (dir.getFileName().toStdString(), minor);
        if (pitch < 0 || minor)
            continue; // not a key folder (e.g. "Ableton Folder Info")
        for (const auto& f : dir.findChildFiles (juce::File::findFiles, false))
        {
            if (! isAudioFile (f))
                continue;
            const int n = pbc::padSoundNumber (f.getFileName().toStdString());
            if (n <= 0 || n == MainComponent::basePadSound)
                continue;
            auto& ps = found[n];
            if (ps.files[(size_t) pitch] == juce::File())
                ps.files[(size_t) pitch] = f;
            if (ps.label.isEmpty())
                ps.label = juce::String (pbc::padSoundLabel (f.getFileName().toStdString()));
        }
    }
    return found;
}

static juce::File padListFile() { return Library::appDataFolder().getChildFile ("pad.json"); }

// The folder may be on a disk that is asleep, or not here: what was found last time is used at once, then it is looked at again
// in the background.
void MainComponent::scanPadFolder()
{
    PadSounds known;
    if (const auto v = juce::JSON::parse (padListFile()); v["folder"].toString() == settings.padFolder && settings.padFolder.isNotEmpty())
        if (const auto* list = v["sounds"].getArray())
            for (const auto& x : *list)
            {
                auto& ps = known[(int) x["number"]];
                ps.label = x["label"].toString();
                for (int k = 0; k < 12; ++k)
                    if (const auto path = x["files"][k].toString(); path.isNotEmpty()) ps.files[(size_t) k] = juce::File (path);
            }
    setPadSounds (std::move (known));
    if (settings.padFolder.isEmpty()) return;
    juce::Component::SafePointer<MainComponent> safe (this);
    filePool.addJob ([safe, path = settings.padFolder]
    {
        auto found = readPadFolder (juce::File (path));
        if (found.empty()) return; // not here now: what is known stays
        juce::MessageManager::callAsync ([safe, path, found = std::move (found)]() mutable
        {
            if (safe == nullptr || safe->settings.padFolder != path) return;
            safe->keepPadSounds (found);
            safe->setPadSounds (std::move (found));
            safe->applySongPad();
        });
    });
}

void MainComponent::keepPadSounds (const PadSounds& sounds) const
{
    juce::Array<juce::var> list;
    for (const auto& [n, ps] : sounds)
    {
        auto* x = new juce::DynamicObject();
        x->setProperty ("number", n);
        x->setProperty ("label", ps.label);
        juce::Array<juce::var> files;
        for (const auto& f : ps.files) files.add (f.getFullPathName());
        x->setProperty ("files", files);
        list.add (juce::var (x));
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("folder", settings.padFolder);
    o->setProperty ("sounds", list);
    const auto text = juce::JSON::toString (juce::var (o), false);
    if (padListFile().loadFileAsString() != text) padListFile().replaceWithText (text);
}

void MainComponent::setPadSounds (PadSounds sounds)
{
    padSounds = std::move (sounds);
    auto& own = padSounds[basePadSound]; // always there, also without a folder
    own.label = "Sequenze";
    for (int k = 0; k < 12; ++k) own.files[(size_t) k] = AudioEngine::basePad (k);
}

juce::String MainComponent::padSoundName (int sound) const
{
    const auto it = padSounds.find (sound);
    if (it == padSounds.end())
        return {};
    return sound == basePadSound ? it->second.label : juce::String (sound).paddedLeft ('0', 2) + "  " + it->second.label;
}

int MainComponent::defaultPadSound() const
{
    return padSounds.count (settings.padDefault) > 0 || padSounds.empty() ? settings.padDefault : padSounds.begin()->first;
}

void MainComponent::choosePadFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Cartella pad (una cartella per tonalita')",
                                                   settings.padFolder.isNotEmpty() ? juce::File (settings.padFolder) : lastFolder);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& fc)
    {
        const auto folder = fc.getResult();
        if (! folder.isDirectory())
            return;
        auto found = readPadFolder (folder);
        if (found.empty())
        {
            transientStatus = "Nessun pad trovato: servono cartelle C, C#, D... con file numerati (01, 02...)";
            return;
        }
        settings.padFolder = folder.getFullPathName();
        if (found.count (settings.padDefault) == 0) settings.padDefault = found.begin()->first;
        transientStatus = "Pad: " + juce::String ((int) found.size()) + " suoni in 12 tonalita'";
        keepPadSounds (found);
        setPadSounds (std::move (found));
        saveAppSettings();
        applySongPad();
    });
}

MainComponent::PadPick MainComponent::resolveSongPad (const pbc::Song& song, juce::File& file, int& pitch) const
{
    pitch = -1;
    if (! song.padFile.empty())
    {
        file = juce::File (juce::String (song.padFile));
        if (disk::Copies::get().available (file))
            return PadPick::File;
    }
    if (song.padSound < 0)
        return PadPick::None;

    bool minor = false;
    if (! song.padKey.empty())
    {
        pitch = pbc::keyPitchClass (song.padKey, minor);
        if (pitch >= 0 && minor)
            pitch = (pitch + 3) % 12; // the relative major has the same notes
    }
    else
    {
        pitch = pbc::keyPitchClass (song.currentKey(), minor);
        if (pitch >= 0 && minor)
            pitch = song.padSound > 0 ? (pitch + 3) % 12 : -1; // minor keys: no pad unless a sound is picked
    }
    if (pitch < 0)
        return PadPick::None;

    auto it = padSounds.find (song.padSound > 0 ? song.padSound : defaultPadSound());
    if (it == padSounds.end())
        it = padSounds.begin();
    file = it->second.files[(size_t) pitch];
    return file != juce::File() ? PadPick::File : PadPick::None; // (as found in the folder: the disk is not asked here)
}

void MainComponent::applySongPad()
{
    const auto& song = engine.getSong();
    engine.setPadCutoff (song.padCutoffHz);
    juce::File file;
    int pitch = -1;
    switch (resolveSongPad (song, file, pitch))
    {
        case PadPick::Keep:
            break;
        case PadPick::None:
            if (engine.hasPad() || engine.padLoading())
                engine.clearPad(); // fades out
            padButton.setOn (false);
            break;
        case PadPick::File:
            if (file != engine.currentPadFile() || engine.padLoading())
                engine.loadPadAsync (file); // cross-fades into it if the pad is playing
            break;
    }
}

void MainComponent::setSongPadSound (int sound)
{
    auto& song = engine.songForEditing();
    song.padSound = sound;
    song.padFile.clear();
    syncCurrentSong();
    applySongPad();
}

void MainComponent::setSongPadKey (int pitch)
{
    auto& song = engine.songForEditing();
    juce::File file;
    int shown = -1;
    resolveSongPad (song, file, shown);
    if (pitch >= 0 && pitch == shown && engine.isPadPlaying())
    {
        engine.setPadPlaying (false); // the lit key again: the pad stops
        padButton.setOn (false);
        return;
    }
    song.padKey = pitch >= 0 ? padKeyNames[pitch] : "";
    song.padFile.clear();
    if (song.padSound < 0)
        song.padSound = 0;
    syncCurrentSong();

    if (resolveSongPad (song, file, shown) != PadPick::File)
    {
        applySongPad();
        return;
    }
    if (file == engine.currentPadFile() && ! engine.padLoading())
        engine.setPadPlaying (true);
    else
    {
        if (! engine.isPadPlaying())
        {
            engine.setPadPlaying (false);
            engine.setPadWanted (true); // starts with the new key, not the old one
        }
        engine.loadPadAsync (file);
    }
    padButton.setOn (true);
}

void MainComponent::setSongPadLevel (float db, bool done)
{
    auto& song = engine.songForEditing();
    song.padGainDb = db;
    if (! song.padMuted)
        engine.setPadGainDb (db);
    if (done)
    {
        syncCurrentSong();
        mixer.rebuild(); // the Pad strip shows the same level
    }
}

void MainComponent::setSongPadCutoff (float hz, bool done)
{
    engine.songForEditing().padCutoffHz = hz;
    engine.setPadCutoff (hz);
    if (done)
        syncCurrentSong();
}

// The pad keys: like a MainStage pad patch - twelve keys, the sound, volume and cutoff.
class PadPanel : public juce::Component, private juce::Timer
{
public:
    explicit PadPanel (MainComponent& o) : owner (o)
    {
        addAndMakeVisible (sound);
        sound.onChange = [this] { soundChosen(); };

        for (int i = 0; i < 12; ++i)
        {
            auto* b = keys.add (new ui::IconButton (ui::IconButton::Icon::None, padKeyNames[i]));
            b->setToggleable (true);
            b->setOnColour (juce::Colour (0xff8fb8ff));
            b->setFontSize (20.0f);
            b->onClick = [this, i] { owner.setSongPadKey (i); refresh(); };
            addAndMakeVisible (b);
        }
        autoButton.setToggleable (true);
        autoButton.setOnColour (ui::col::accent);
        autoButton.onClick = [this] { owner.setSongPadKey (-1); refresh(); };
        addAndMakeVisible (autoButton);
        folderButton.onClick = [this] { owner.choosePadFolder(); };
        addChildComponent (folderButton);

        auto knob = [this] (juce::Slider& k, juce::Label& l, const juce::String& name)
        {
            k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
            k.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (0xff8fb8ff));
            k.setColour (juce::Slider::rotarySliderOutlineColourId, ui::col::raised);
            k.setColour (juce::Slider::thumbColourId, ui::col::text);
            k.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
            k.setColour (juce::Slider::textBoxTextColourId, ui::col::text);
            addAndMakeVisible (k);
            l.setText (name, juce::dontSendNotification);
            l.setJustificationType (juce::Justification::centred);
            l.setColour (juce::Label::textColourId, ui::col::textDim);
            l.setFont (ui::font (13.0f));
            l.setInterceptsMouseClicks (false, false);
            addAndMakeVisible (l);
            k.onDragStart = [this] { refreshValues(); };
        };
        knob (level, levelLabel, "Volume");
        level.setRange (-40.0, 6.0, 0.1);
        level.setDoubleClickReturnValue (true, -3.0);
        level.textFromValueFunction = [] (double v) { return juce::String (v, 1).replaceCharacter ('.', ',') + " dB"; };
        level.onValueChange = [this] { repaint(); if (! updating) owner.setSongPadLevel ((float) level.getValue(), ! level.isMouseButtonDown()); };
        level.onDragEnd = [this] { owner.setSongPadLevel ((float) level.getValue(), true); };

        knob (cutoff, cutoffLabel, "Cutoff");
        cutoff.setRange (200.0, 20000.0, 1.0);
        cutoff.setSkewFactorFromMidPoint (2000.0);
        cutoff.setDoubleClickReturnValue (true, 20000.0);
        cutoff.textFromValueFunction = [] (double v)
        {
            if (v >= 19500.0) return juce::String ("Aperto");
            return v >= 1000.0 ? juce::String (v / 1000.0, 1).replaceCharacter ('.', ',') + " kHz" : juce::String ((int) v) + " Hz";
        };
        cutoff.onValueChange = [this] { repaint(); if (! updating) owner.setSongPadCutoff ((float) cutoff.getValue(), ! cutoff.isMouseButtonDown()); };
        cutoff.onDragEnd = [this] { owner.setSongPadCutoff ((float) cutoff.getValue(), true); };

        refresh();
        setSize (300, 412);
        startTimerHz (8);
    }

    ~PadPanel() override
    {
        owner.syncCurrentSong(); // whatever was turned last is kept with the song
        owner.padMoreButton.setIcon (ui::IconButton::Icon::TriDown);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (ui::col::panel);
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (13.0f, true));
        g.drawText ("PAD", 12, 8, 60, 20, juce::Justification::centredLeft);
        // the knob values, under each knob
        g.setColour (ui::col::text);
        g.setFont (ui::font (15.0f, true));
        g.drawText (level.getTextFromValue (level.getValue()), levelLabel.getBounds().translated (0, -20), juce::Justification::centred);
        g.drawText (cutoff.getTextFromValue (cutoff.getValue()), cutoffLabel.getBounds().translated (0, -20), juce::Justification::centred);
        if (owner.padSounds.empty())
        {
            g.setColour (ui::col::textDim);
            g.setFont (ui::font (13.0f));
            g.drawFittedText ("Scegli la cartella dei pad: dentro, una cartella per tonalita' (C, C#, D...) con i suoni numerati (01, 02...).",
                              getLocalBounds().reduced (16).withTrimmedTop (60).withHeight (70), juce::Justification::centred, 4);
        }
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12);
        r.removeFromTop (24);
        sound.setBounds (r.removeFromTop (30));
        r.removeFromTop (10);
        auto grid = r.removeFromTop (3 * 52);
        const int w = (grid.getWidth() - 3 * 6) / 4;
        for (int i = 0; i < 12; ++i)
            keys[i]->setBounds (grid.getX() + (i % 4) * (w + 6), grid.getY() + (i / 4) * 52, w, 46);
        folderButton.setBounds (grid.withSizeKeepingCentre (160, 36).translated (0, 50));
        r.removeFromTop (4);
        autoButton.setBounds (r.removeFromTop (28).withSizeKeepingCentre (150, 28));
        r.removeFromTop (8);
        auto knobs = r;
        auto left = knobs.removeFromLeft (knobs.getWidth() / 2);
        levelLabel.setBounds (left.removeFromBottom (16));
        left.removeFromBottom (22); // the value
        level.setBounds (left);
        cutoffLabel.setBounds (knobs.removeFromBottom (16));
        knobs.removeFromBottom (22);
        cutoff.setBounds (knobs);
    }

private:
    void timerCallback() override { refresh(); }
    void refreshValues() { repaint(); }

    void refresh()
    {
        const juce::ScopedValueSetter<bool> svs (updating, true);
        const auto& song = owner.engine.getSong();
        const bool haveFolder = ! owner.padSounds.empty();

        // the sound (rebuilt only when something changed: the list may be open)
        const juce::String sig = owner.settings.padFolder + "|" + juce::String (owner.settings.padDefault) + "|"
                               + juce::String (song.padSound) + "|" + juce::String (song.padFile);
        if (sig != soundSig && ! sound.isPopupActive())
        {
            soundSig = sig;
            sound.clear (juce::dontSendNotification);
            if (haveFolder)
                sound.addItem ("Base:  " + owner.padSoundName (owner.defaultPadSound()), 1);
            sound.addItem ("Nessun pad", 2);
            sound.addSeparator();
            for (const auto& [n, ps] : owner.padSounds)
                sound.addItem (owner.padSoundName (n), 1000 + n);
            sound.addSeparator();
            sound.addItem ("Altro file...", 3);
            if (! song.padFile.empty())
                sound.setText (juce::File (juce::String (song.padFile)).getFileNameWithoutExtension(), juce::dontSendNotification);
            else if (song.padSound < 0)
                sound.setSelectedId (2, juce::dontSendNotification);
            else if (song.padSound > 0 && owner.padSounds.count (song.padSound) > 0)
                sound.setSelectedId (1000 + song.padSound, juce::dontSendNotification);
            else if (haveFolder)
                sound.setSelectedId (1, juce::dontSendNotification);
        }

        // the keys: the one in use is lit while the pad plays, outlined when it is ready
        juce::File file;
        int pitch = -1;
        owner.resolveSongPad (song, file, pitch);
        const bool playing = owner.engine.isPadPlaying();
        for (int i = 0; i < 12; ++i)
        {
            keys[i]->setVisible (haveFolder);
            keys[i]->setOn (i == pitch && playing);
            keys[i]->setOnColour (juce::Colour (0xff8fb8ff));
        }
        autoButton.setVisible (haveFolder && ! song.currentKey().empty());
        bool minor = false;
        const int songPitch = pbc::keyPitchClass (song.currentKey(), minor);
        autoButton.setText (song.currentKey().empty() ? juce::String ("Key canzone") : "Key canzone  " + juce::String (song.currentKey()));
        autoButton.setOn (song.padKey.empty() && songPitch >= 0);
        folderButton.setVisible (! haveFolder);
        selectedPitch = pitch;

        if (! level.isMouseButtonDown())
            level.setValue (song.padGainDb, juce::dontSendNotification);
        if (! cutoff.isMouseButtonDown())
            cutoff.setValue (song.padCutoffHz, juce::dontSendNotification);
        repaint();
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        // the chosen key, when the pad is not playing: a thin outline
        if (selectedPitch >= 0 && ! owner.engine.isPadPlaying() && keys[selectedPitch]->isVisible())
        {
            g.setColour (juce::Colour (0xff8fb8ff).withAlpha (0.8f));
            g.drawRoundedRectangle (keys[selectedPitch]->getBounds().toFloat().reduced (0.5f), ui::corner (6.0f), 1.5f);
        }
    }

    void soundChosen()
    {
        if (updating)
            return;
        const int id = sound.getSelectedId();
        if (id == 1) owner.setSongPadSound (0);
        else if (id == 2) owner.setSongPadSound (-1);
        else if (id == 3) { soundSig.clear(); owner.choosePad(); }
        else if (id > 1000) owner.setSongPadSound (id - 1000);
        refresh();
    }

    MainComponent& owner;
    juce::ComboBox sound;
    juce::OwnedArray<ui::IconButton> keys;
    ui::IconButton autoButton { ui::IconButton::Icon::None, "Key canzone" };
    ui::IconButton folderButton { ui::IconButton::Icon::None, "Cartella pad..." };
    juce::Slider level, cutoff;
    juce::Label levelLabel, cutoffLabel;
    bool updating = false;
    int selectedPitch = -1;
    juce::String soundSig;
};

void MainComponent::showPadPanel()
{
    if (padCallout != nullptr)
    {
        padCallout->dismiss(); // a second click closes it
        return;
    }
    padCallout = &juce::CallOutBox::launchAsynchronously (std::make_unique<PadPanel> (*this), padMoreButton.getScreenBounds(), nullptr);
    padMoreButton.setIcon (ui::IconButton::Icon::TriUp); // (the panel turns it back when it goes)
}

// ---------------------------------------------------------------------------------------------
// Files that moved: find them again by name in a folder the user picks
// ---------------------------------------------------------------------------------------------

juce::File MainComponent::resolveSongPath (const std::string& path) const
{
    const juce::String p (path);
    return juce::File::isAbsolutePath (p) ? juce::File (p) : lastFolder.getChildFile (p);
}

int MainComponent::countMissingFiles (const pbc::Song& song) const
{
    int missing = 0;
    auto copy = song;
    copy.relinkFiles ([&] (const std::string& path)
    {
        if (! disk::Copies::get().available (resolveSongPath (path)))
            ++missing;
        return std::string();
    });
    return missing;
}

void MainComponent::offerRelink (const juce::String& songId, int missing)
{
    const auto* ls = library.findSong (songId);
    const juce::String title = ls != nullptr ? juce::String (ls->song.title) : juce::String();
    auto options = juce::MessageBoxOptions()
                       .withTitle (title + (missing == 1 ? ": manca 1 file" : ": mancano " + juce::String (missing) + " file"))
                       .withMessage ("Scegli la cartella dove sono ora.")
                       .withButton ("Scegli...")
                       .withAssociatedComponent (this)
                       .withButton ("Annulla");
    juce::AlertWindow::showAsync (options, [this] (int r) { if (r == 1) chooseRelinkFolder(); });
}

void MainComponent::chooseRelinkFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Dove sono ora i file?", lastFolder);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [this] (const juce::FileChooser& fc)
    {
        const auto folder = fc.getResult();
        if (folder.isDirectory())
            relinkFromFolder (folder);
    });
}

void MainComponent::relinkFromFolder (const juce::File& folder)
{
    // every audio file under the folder, by name (several songs often have a "Click.wav")
    std::map<juce::String, juce::Array<juce::File>> byName;
    int scanned = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*.wav;*.aif;*.aiff;*.mp3;*.flac;*.m4a;*.ogg", juce::File::findFiles))
    {
        byName[entry.getFile().getFileName().toLowerCase()].add (entry.getFile());
        if (++scanned > 100000)
            break;
    }

    // the best match: same name, and the most folder names in common going up (".../Song X/Click.wav")
    auto find = [&] (const std::string& oldPath) -> std::string
    {
        if (resolveSongPath (oldPath).existsAsFile())
            return {};
        const juce::File old (juce::String (oldPath).replaceCharacter ('\\', '/'));
        const auto it = byName.find (old.getFileName().toLowerCase());
        if (it == byName.end())
            return {};
        const juce::File* best = nullptr;
        int bestScore = -1;
        bool tie = false;
        for (const auto& f : it->second)
        {
            int score = 0;
            auto a = old.getParentDirectory();
            auto b = f.getParentDirectory();
            while (score < 8 && a.getFileName().isNotEmpty() && a.getFileName().equalsIgnoreCase (b.getFileName()))
            {
                ++score;
                a = a.getParentDirectory();
                b = b.getParentDirectory();
            }
            if (score > bestScore) { best = &f; bestScore = score; tie = false; }
            else if (score == bestScore) tie = true;
        }
        if (best == nullptr || (tie && it->second.size() > 1))
            return {}; // not sure which one: leave it
        return best->getFullPathName().toStdString();
    };

    syncCurrentSong();
    int files = 0, songs = 0, still = 0;
    std::vector<std::pair<juce::String, pbc::Song>> changed;
    for (const auto& ls : library.songs())
    {
        auto song = ls.song;
        const int n = song.relinkFiles (find);
        if (n > 0)
        {
            files += n;
            ++songs;
            changed.emplace_back (ls.id, song);
        }
        still += countMissingFiles (song);
    }
    for (const auto& [id, song] : changed)
        library.updateSong (id, song);
    setlistPanel.refresh();

    transientStatus = files == 0 ? juce::String ("Nessun file ritrovato in questa cartella")
                                 : "Ritrovati " + juce::String (files) + " file in " + juce::String (songs)
                                       + (songs == 1 ? " canzone" : " canzoni")
                                       + (still > 0 ? " - ne mancano ancora " + juce::String (still) : juce::String());

    // the current song again, with its files
    if (currentSongId.isNotEmpty() && ! engine.isPlaying())
    {
        const bool touched = std::any_of (changed.begin(), changed.end(), [&] (const auto& c) { return c.first == currentSongId; });
        if (touched)
        {
            const auto id = currentSongId;
            const auto message = transientStatus;
            currentSongId.clear();
            loadSongById (id);
            transientStatus = message;
        }
    }
    repaint();
}

// ---------------------------------------------------------------------------------------------
// Diagnosis: audio dropouts and CPU, written to a text file (to look at after a service)
// ---------------------------------------------------------------------------------------------

juce::File MainComponent::diagnosisFile()
{
    return Library::appDataFolder().getChildFile ("diagnosi.txt");
}

void MainComponent::logDiagnosis (const juce::String& line)
{
    auto f = diagnosisFile();
    if (f.getSize() > 2 * 1024 * 1024) // keep it small
        f.replaceWithText ("");
    f.appendText (juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H:%M:%S") + "  " + line + "\n");
}

void MainComponent::logAudioHealth()
{
    auto* dev = deviceManager.getCurrentAudioDevice();
    if (dev == nullptr)
        return;
    const bool sounding = engine.isPlaying() || deckAudible() || engine.isClickFirst();
    const int xruns = dev->getXRunCount();
    const double cpu = deviceManager.getCpuUsage();
    const juce::String setup = dev->getName() + " " + juce::String (dev->getCurrentSampleRate(), 0) + " Hz, buffer "
                               + juce::String (dev->getCurrentBufferSizeSamples());
    if (setup != lastDiagSetup)
    {
        lastDiagSetup = setup;
        logDiagnosis ("scheda: " + setup + ", latenza uscita " + juce::String (dev->getOutputLatencyInSamples()) + " campioni");
    }
    const juce::String song = currentSongId.isNotEmpty() ? juce::String (engine.getSong().title) : juce::String ("-");
    if (xruns > lastXruns && lastXruns >= 0)
    {
        logDiagnosis ("INTERRUZIONE AUDIO x" + juce::String (xruns - lastXruns) + "  cpu " + juce::String (juce::roundToInt (cpu * 100)) + "%  "
                      + (sounding ? "in play: " : "fermo: ") + song);
        if (sounding)
            transientStatus = "Interruzione audio (" + juce::String (xruns) + "): se si ripete, buffer piu' grande";
    }
    else if (sounding && cpu > 0.75)
        logDiagnosis ("cpu alta " + juce::String (juce::roundToInt (cpu * 100)) + "%  " + song);
    lastXruns = xruns;
    if (const int late = disk::DiskStream::missed.load(); late != lastMissed)
    {
        lastMissed = late;
        if (sounding) logDiagnosis ("disco in ritardo: " + song);
    }
    if (sounding != diagWasSounding)
    {
        diagWasSounding = sounding;
        logDiagnosis ((sounding ? "play: " : "stop: ") + song + "  cpu " + juce::String (juce::roundToInt (cpu * 100)) + "%");
    }
}

// ---------------------------------------------------------------------------------------------
// Skins: colours, corners and type for the whole window, at once
// ---------------------------------------------------------------------------------------------

const juce::Array<int>& MainComponent::zoomSteps()
{
    static const juce::Array<int> steps { 90, 100, 110, 125, 150 };
    return steps;
}

bool MainComponent::zoomFits (int percent)
{
    auto& desktop = juce::Desktop::getInstance();
    const auto* d = desktop.getDisplays().getPrimaryDisplay();
    if (d == nullptr || percent <= 100) return true;
    const double now = desktop.getGlobalScaleFactor();
    return d->userArea.getWidth() * now >= minWidth * percent / 100.0 && d->userArea.getHeight() * now >= minHeight * percent / 100.0;
}

void MainComponent::setZoom (int percent)
{
    settings.zoom = percent;
    auto& desktop = juce::Desktop::getInstance();
    const float before = desktop.getGlobalScaleFactor(), after = (float) percent / 100.0f;
    if (std::abs (before - after) < 0.001f) return;
    auto* window = dynamic_cast<juce::ResizableWindow*> (getTopLevelComponent());
    const auto old = window != nullptr ? window->getBounds() : juce::Rectangle<int>();
    desktop.setGlobalScaleFactor (after);
    glowImage = {};
    if (window != nullptr && ! window->isFullScreen() && ! coveringScreen)
    {
        auto b = (old.toFloat() * (before / after)).toNearestInt();
        b.setSize (juce::jmax (minWidth, b.getWidth()), juce::jmax (minHeight, b.getHeight()));
        if (const auto* d = desktop.getDisplays().getDisplayForRect (b))
            b = b.constrainedWithin (d->userArea);
        window->setBounds (b);
    }
    if (onLookChanged) onLookChanged();
    repaint();
}

void MainComponent::setBoldText (bool on)
{
    ui::boldText = settings.boldText = on;
    setSkin (settings.skin); // everything takes its font again
}

void MainComponent::setSkin (int skin)
{
    ui::applySkin ((ui::Skin) skin);
    glowImage = {};
    {
        const bool b = ui::board();
        for (auto* x : { &menuButton, &editButton, &padButton, &keyButton }) x->setFontSize (b ? ui::even (14.0f) : 12.0f);
        for (auto* x : { &keyMapButton, &midiMapButton }) x->setFontSize (b ? ui::even (14.0f) : 10.0f);
        menuButton.setIcon (b ? ui::IconButton::Icon::None : ui::IconButton::Icon::Menu);
        menuButton.setText (b ? "Menu" : "");
        playButton.setMain (true);
        followButton.setFontSize (b ? ui::even (13.0f) : 10.0f);
        fitButton.setFontSize (b ? ui::even (13.0f) : 10.0f);
        zoomOutButton.setFontSize (b ? ui::even (13.0f) : 14.0f);
        zoomInButton.setFontSize (b ? ui::even (13.0f) : 14.0f);
        timelineButton.setFontSize (b ? 12.0f : 11.0f);
        timelineButton.setAlignLeft (b);
        updateKeyButton();
    }
    for (juce::Component* c : { (juce::Component*) &timeline, (juce::Component*) &sectionBar, (juce::Component*) &mixer })
        c->setOpaque (! ui::glass); // glass: what is behind shows through
    if (auto* lf = dynamic_cast<ui::LookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
        lf->refreshColours();
    if (auto* top = getTopLevelComponent())
        top->sendLookAndFeelChange();
    mixer.rebuild();
    if (onLookChanged) onLookChanged();
    resized();
    repaint();
}
