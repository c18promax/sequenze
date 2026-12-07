#include "MainComponent.h"
#include "GuideKitData.h"
#include "Parts.h"

namespace
{
juce::String formatClock (double seconds)
{
    const double s = juce::jmax (0.0, seconds);
    return juce::String::formatted ("%02d:%04.1f", (int) (s / 60.0), std::fmod (s, 60.0));
}

juce::String formatShort (double seconds)
{
    const int s = (int) juce::jmax (0.0, std::floor (seconds));
    return juce::String::formatted ("%d:%02d", s / 60, s % 60);
}

// ---------------------------------------------------------------------------------------------
// Settings dialog content
// ---------------------------------------------------------------------------------------------
class SettingsPanel : public juce::Component,
                      private juce::Timer
{
public:
    explicit SettingsPanel (MainComponent& m) : owner (m)
    {
        auto& song = owner.getEngine().getSong();
        titleEditor.setText (juce::String (song.title), false);
        keyEditor.setText (juce::String (song.key), false);
        bpmEditor.setText (juce::String (song.tempo.initialBpm(), 1), false);
        offsetEditor.setText (juce::String (song.tempo.firstBarSeconds(), 3), false);
        bpmEditor.setInputRestrictions (7, "0123456789.");
        offsetEditor.setInputRestrictions (9, "0123456789.");

        ltcChannelBox.addItem ("Off", 1);
        for (int i = 1; i <= juce::jmax (2, owner.getEngine().getNumOutputChannels()); ++i)
            ltcChannelBox.addItem ("Uscita " + juce::String (i), i + 1);
        ltcChannelBox.setSelectedId (owner.settings.ltcChannel + 2, juce::dontSendNotification);

        ltcRateBox.addItem ("24 fps", 1);
        ltcRateBox.addItem ("25 fps", 2);
        ltcRateBox.addItem ("29.97 fps DF", 3);
        ltcRateBox.addItem ("30 fps", 4);
        ltcRateBox.setSelectedId (owner.settings.ltcRateIndex + 1, juce::dontSendNotification);

        auto setupSlider = [] (juce::Slider& s, double v)
        {
            s.setSliderStyle (juce::Slider::LinearHorizontal);
            s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 38, 18);
            s.setRange (0.0, 1.0, 0.01);
            s.setValue (v, juce::dontSendNotification);
            s.setColour (juce::Slider::trackColourId, ui::col::accent);
            s.setColour (juce::Slider::thumbColourId, ui::col::text);
            s.setColour (juce::Slider::backgroundColourId, ui::col::line);
            s.setColour (juce::Slider::textBoxTextColourId, ui::col::textDim);
            s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        };
        setupSlider (accentSlider, owner.settings.clickAccent);
        setupSlider (quarterSlider, owner.settings.clickQuarter);
        setupSlider (eighthSlider, owner.settings.clickEighth);
        setupSlider (sixteenthSlider, owner.settings.clickSixteenth);

        for (auto* c : std::initializer_list<juce::Component*> { &titleEditor, &keyEditor, &bpmEditor, &offsetEditor,
                                                                &ltcChannelBox, &ltcRateBox, &accentSlider, &quarterSlider,
                                                                &eighthSlider, &sixteenthSlider, &applyButton, &audioButton })
            addAndMakeVisible (c);

        for (auto* e : { &titleEditor, &keyEditor, &bpmEditor, &offsetEditor })
        {
            e->setColour (juce::TextEditor::backgroundColourId, ui::col::panelHi);
            e->setColour (juce::TextEditor::textColourId, ui::col::text);
            e->setColour (juce::TextEditor::outlineColourId, ui::col::line);
            e->setColour (juce::TextEditor::focusedOutlineColourId, ui::col::accent);
        }
        for (auto* c : { &ltcChannelBox, &ltcRateBox })
        {
            c->setColour (juce::ComboBox::backgroundColourId, ui::col::panelHi);
            c->setColour (juce::ComboBox::outlineColourId, ui::col::line);
            c->setColour (juce::ComboBox::textColourId, ui::col::text);
        }

        applyButton.setText ("APPLICA AL BRANO");
        applyButton.onClick = [this]
        {
            auto& edited = owner.getEngine().songForEditing();
            if (! owner.getEngine().isPlaying())
            {
                edited.title = titleEditor.getText().toStdString();
                edited.key = keyEditor.getText().toStdString();
                const double bpm = juce::jlimit (30.0, 300.0, bpmEditor.getText().getDoubleValue());
                owner.applyTempo (bpm, juce::jmax (0.0, offsetEditor.getText().getDoubleValue()));
            }
            owner.repaint();
        };
        audioButton.setText ("IMPOSTAZIONI AUDIO...");
        audioButton.onClick = [this] { owner.showAudioSettings(); };

        ltcChannelBox.onChange = [this] { owner.settings.ltcChannel = ltcChannelBox.getSelectedId() - 2; owner.applyLtcSettings(); };
        ltcRateBox.onChange = [this] { owner.settings.ltcRateIndex = ltcRateBox.getSelectedId() - 1; owner.applyLtcSettings(); };
        auto clickChanged = [this]
        {
            owner.settings.clickAccent = (float) accentSlider.getValue();
            owner.settings.clickQuarter = (float) quarterSlider.getValue();
            owner.settings.clickEighth = (float) eighthSlider.getValue();
            owner.settings.clickSixteenth = (float) sixteenthSlider.getValue();
            owner.applyClickLevels();
        };
        for (auto* s : { &accentSlider, &quarterSlider, &eighthSlider, &sixteenthSlider })
            s->onValueChange = clickChanged;

        // ---- right column: key versions + leveller -----------------------------------------------
        for (auto* c : std::initializer_list<juce::Component*> { &versionBox, &addVersionButton, &semitoneBox, &prepareButton,
                                                                &deleteButton, &levellerButton, &targetSlider })
            addAndMakeVisible (c);
        for (auto* c : { &versionBox, &semitoneBox })
        {
            c->setColour (juce::ComboBox::backgroundColourId, ui::col::panelHi);
            c->setColour (juce::ComboBox::outlineColourId, ui::col::line);
            c->setColour (juce::ComboBox::textColourId, ui::col::text);
        }
        refreshVersions();
        versionBox.onChange = [this]
        {
            if (! owner.selectKeyVersion (versionBox.getSelectedId() - 2))
                refreshVersions();
        };

        const auto baseKey = juce::String (song.key);
        for (int st = -6; st <= 6; ++st)
        {
            if (st == 0) continue;
            juce::String text = (st > 0 ? "+" : "") + juce::String (st);
            if (baseKey.isNotEmpty()) text << "   ->   " << juce::String (pbc::transposeKeyName (song.key, st));
            semitoneBox.addItem (text, st + 100);
        }
        semitoneBox.setSelectedId (102, juce::dontSendNotification);

        addVersionButton.setText ("AGGIUNGI FILE IN ALTRA TONALITA'...");
        addVersionButton.onClick = [this] { owner.addKeyVersionFromFiles(); };
        prepareButton.setText ("PREPARA");
        prepareButton.onClick = [this] { owner.startTranspose (semitoneBox.getSelectedId() - 100); refreshVersions(); };
        deleteButton.setText ("ELIMINA VERSIONI TRASPOSTE");
        deleteButton.onClick = [this] { owner.deleteGeneratedVersions(); refreshVersions(); };

        levellerButton.setToggleable (true);
        levellerButton.setOn (owner.settings.levellerOn);
        levellerButton.setText (owner.settings.levellerOn ? "ATTIVO" : "SPENTO");
        levellerButton.onClick = [this]
        {
            owner.settings.levellerOn = ! owner.settings.levellerOn;
            levellerButton.setOn (owner.settings.levellerOn);
            levellerButton.setText (owner.settings.levellerOn ? "ATTIVO" : "SPENTO");
            owner.applyLeveller();
        };
        targetSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        targetSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 18);
        targetSlider.setRange (-24.0, -12.0, 0.5);
        targetSlider.setTextValueSuffix (" LUFS");
        targetSlider.setValue (owner.settings.levellerTarget, juce::dontSendNotification);
        targetSlider.setColour (juce::Slider::trackColourId, ui::col::accent);
        targetSlider.setColour (juce::Slider::thumbColourId, ui::col::text);
        targetSlider.setColour (juce::Slider::backgroundColourId, ui::col::line);
        targetSlider.setColour (juce::Slider::textBoxTextColourId, ui::col::textDim);
        targetSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        targetSlider.onValueChange = [this]
        {
            owner.settings.levellerTarget = (float) targetSlider.getValue();
            owner.applyLeveller();
        };

        startTimerHz (4);
        setSize (900, 520);
    }

    void refreshVersions()
    {
        const auto& song = owner.getEngine().getSong();
        versionBox.clear (juce::dontSendNotification);
        versionBox.addItem ("Originale" + (song.key.empty() ? juce::String() : "  (" + juce::String (song.key) + ")"), 1);
        for (size_t i = 0; i < song.versions.size(); ++i)
        {
            const auto& v = song.versions[i];
            juce::String text (v.key);
            if (v.generated) text << "   (preparata " << (v.semitones > 0 ? "+" : "") << v.semitones << ")";
            else text << "   (file)";
            versionBox.addItem (text, (int) i + 2);
        }
        versionBox.setSelectedId (song.activeVersion + 2, juce::dontSendNotification);
        lastVersionCount = (int) song.versions.size();
        lastActive = song.activeVersion;
    }

    void timerCallback() override
    {
        const auto& song = owner.getEngine().getSong();
        if ((int) song.versions.size() != lastVersionCount || song.activeVersion != lastActive)
            refreshVersions();
        const bool busy = owner.isTransposing();
        prepareButton.setText (busy ? "IN CORSO..." : "PREPARA");
        prepareButton.setEnabled (! busy && ! song.isEmpty());
        addVersionButton.setEnabled (! song.isEmpty());
        versionBox.setEnabled (! owner.getEngine().isPlaying());
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (ui::col::bg);
        auto header = [&] (const juce::String& text, int y)
        {
            g.setColour (ui::col::accent);
            g.setFont (ui::font (10.5f, true));
            g.drawText (text, 20, y, leftW - 40, 14, juce::Justification::centredLeft, false);
            g.setColour (ui::col::line);
            g.fillRect (20, y + 17, leftW - 40, 1);
        };
        auto label = [&] (const juce::String& text, int y)
        {
            g.setColour (ui::col::textDim);
            g.setFont (ui::font (12.0f));
            g.drawText (text, 20, y, 140, 24, juce::Justification::centredLeft, false);
        };

        header ("BRANO", 16);
        label ("Titolo", 40);
        label ("Tonalita'", 70);
        label ("BPM", 100);
        label ("Inizio battuta 1 (s)", 130);

        header ("TIMECODE (LTC)", 210);
        label ("Uscita", 234);
        label ("Frame rate", 264);

        const int rx = 470;
        auto headerR = [&] (const juce::String& text, int y)
        {
            g.setColour (ui::col::accent);
            g.setFont (ui::font (10.5f, true));
            g.drawText (text, rx, y, getWidth() - rx - 20, 14, juce::Justification::centredLeft, false);
            g.setColour (ui::col::line);
            g.fillRect (rx, y + 17, getWidth() - rx - 20, 1);
        };
        auto labelR = [&] (const juce::String& text, int y)
        {
            g.setColour (ui::col::textDim);
            g.setFont (ui::font (12.0f));
            g.drawText (text, rx, y, 100, 24, juce::Justification::centredLeft, false);
        };
        auto noteR = [&] (const juce::String& text, int y, int h)
        {
            g.setColour (ui::col::textDim.withAlpha (0.8f));
            g.setFont (ui::font (11.0f));
            g.drawFittedText (text, rx, y, getWidth() - rx - 20, h, juce::Justification::topLeft, 4);
        };
        g.setColour (ui::col::line);
        g.fillRect (rx - 25, 16, 1, getHeight() - 32);

        headerR ("TONALITA'", 16);
        labelR ("Versione", 40);
        labelR ("Trasponi", 112);
        noteR ("Le versioni preparate vengono calcolate in background prima del culto: dal vivo il Mac "
               "legge file normali. Batteria, click e guida restano originali; le voci mantengono il timbro. "
               "Sono file FLAC in una cartella cache che puoi eliminare quando vuoi.", 184, 60);

        headerR ("LEVELLER CLICK / GUIDA", 264);
        labelR ("Leveller", 288);
        labelR ("Target", 318);
        noteR ("Guadagno fisso per brano, misurato all'import (LUFS integrati, picco max -1 dBTP). "
               "Si applica alle tracce Click e Guida: clicca sul nome di una traccia nel mixer per cambiarne il tipo.", 352, 60);

        header ("CLICK", 312);
        label ("Accent", 336);
        label ("1/4", 366);
        label ("1/8", 396);
        label ("1/16", 426);
    }

    void resized() override
    {
        const int x = 170, w = leftW - x - 20;
        titleEditor.setBounds (x, 40, w, 24);
        keyEditor.setBounds (x, 70, 80, 24);
        bpmEditor.setBounds (x, 100, 80, 24);
        offsetEditor.setBounds (x, 130, 80, 24);
        applyButton.setBounds (x, 164, 170, 30);
        ltcChannelBox.setBounds (x, 234, 150, 24);
        ltcRateBox.setBounds (x, 264, 150, 24);
        accentSlider.setBounds (x, 336, w, 24);
        quarterSlider.setBounds (x, 366, w, 24);
        eighthSlider.setBounds (x, 396, w, 24);
        sixteenthSlider.setBounds (x, 426, w, 24);
        audioButton.setBounds (20, getHeight() - 52, 210, 32);

        const int rx = 470 + 100, rw = getWidth() - rx - 20;
        versionBox.setBounds (rx, 40, rw, 24);
        addVersionButton.setBounds (470, 72, getWidth() - 470 - 20, 28);
        semitoneBox.setBounds (rx, 112, rw - 110, 24);
        prepareButton.setBounds (rx + rw - 100, 110, 100, 28);
        deleteButton.setBounds (470, 146, getWidth() - 470 - 20, 28);
        levellerButton.setBounds (rx, 288, 90, 24);
        targetSlider.setBounds (rx, 318, rw, 24);
    }

private:
    MainComponent& owner;
    juce::TextEditor titleEditor, keyEditor, bpmEditor, offsetEditor;
    juce::ComboBox ltcChannelBox, ltcRateBox;
    juce::Slider accentSlider, quarterSlider, eighthSlider, sixteenthSlider;
    ui::IconButton applyButton, audioButton;
    juce::ComboBox versionBox, semitoneBox;
    ui::IconButton addVersionButton, prepareButton, deleteButton, levellerButton;
    juce::Slider targetSlider;
    int lastVersionCount = -1, lastActive = -2;
    static constexpr int leftW = 445; // left column (song, LTC, click); right column from x = 470
};
} // namespace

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

    addAndMakeVisible (setlistPanel);
    addAndMakeVisible (sectionBar);
    addAndMakeVisible (timeline);
    addAndMakeVisible (mixer);
    for (auto* b : { &keyButton, &padButton, &padMoreButton, &clickFirstButton, &rewindButton, &playButton, &fadeButton, &editButton, &menuButton,
                     &followButton, &zoomOutButton, &zoomInButton, &fitButton })
        addAndMakeVisible (b);
    padMoreButton.onClick = [this] { showPadPanel(); };

    padButton.setToggleable (true);
    padButton.setOnColour (juce::Colour (0xff8fb8ff));
    keyButton.setToggleable (true);
    keyButton.setOnColour (juce::Colour (0xffd4a72c)); // lit when the song is transposed
    keyButton.onClick = [this] { showKeyMenu(); };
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
            if (padSounds.empty())
                choosePad(); // no pad yet: pick one first
            else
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
            transientStatus = engine.isClickFirst() ? "Click: premi Play, la sequenza parte sul prossimo 1" : juce::String();
        }
        clickFirstButton.setOn (engine.isClickFirst());
    };
    playButton.onClick = [this] { togglePlay(); };
    fadeButton.setToggleable (true);
    fadeButton.setOnColour (ui::col::warn);
    fadeButton.onClick = [this]
    {
        if (juce::ModifierKeys::currentModifiers.isShiftDown())
            engine.fadeOutAndStop (4.0);     // shift: fade everything and stop
        else if (engine.isSequenceFaded())
            engine.fadeInSequence();         // back where it is
        else
            engine.fadeOutSequence (4.0);    // the click goes on
    };
    editButton.onClick = [this] { timeline.setEditMode (editButton.isOn()); };
    menuButton.onClick = [this] { showMenu(); };
    followButton.onClick = [this] { timeline.setFollow (followButton.isOn()); };
    timelineButton.setFontSize (10.0f);
    timelineButton.onClick = [this] { setTimelineHidden (! settings.timelineHidden); saveAppSettings(); };
    addAndMakeVisible (timelineButton);
    zoomOutButton.onClick = [this] { timeline.zoomBy (1.0 / 1.4); };
    zoomInButton.onClick = [this] { timeline.zoomBy (1.4); };
    fitButton.onClick = [this] { timeline.zoomToFit(); };

    mixer.onGuideChannel = [this] (int ch) { settings.guideChannel = ch; saveAppSettings(); };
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
        if (engine.songForEditing().moveTrack (from, to))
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
    setlistPanel.onImportMultitrack = [this] { chooseFiles(); };
    setlistPanel.onNewEmptySong = [this] { askEmptySong(); };
    setlistPanel.onSongRemovedFromLibrary = [this] (const juce::String& id)
    {
        if (id == currentSongId) currentSongId.clear();
        if (id == queuedSongId) queuedSongId.clear();
        analysisQueue.removeString (id);
    };
    setlistPanel.onSetlistSwitched = [this] { saveAppSettings(); };

    library.loadAll();
    loadAppSettings();
    applyMidiClock(); // MIDI clock to the outputs chosen last time

    setSize (1440, 860);
    startTimerHz (30);
}

MainComponent::~MainComponent()
{
    if (padCallout != nullptr)
        delete padCallout.getComponent(); // the pad panel talks to this component
    deviceManager.removeChangeListener (this);
    stopTimer();
    nextDeck.reset();
    retiringDecks.clear();
    deviceManager.removeAudioCallback (&blockClock);
    syncCurrentSong();
    saveAppSettings();
    modelDownload.reset();
    analyzer.reset();
    transposer.reset();
    peakBuilder.reset();
}

// ---------------------------------------------------------------------------------------------
// Layout and painting
// ---------------------------------------------------------------------------------------------

void MainComponent::resized()
{
    auto r = getLocalBounds();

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
    place (editButton, 66, 8);
    place (padMoreButton, 24, 3);
    place (padButton, 60, 8);
    place (keyButton, 96, 0);
    // the transport in the middle of the window (not over the title, not over the buttons on the right)
    const int transportW = 54 + 8 + 54 + 8 + 86 + 8 + 54;
    const int tx = juce::jlimit (336 + 180, juce::jmax (336 + 180, keyButton.getX() - 24 - transportW), getWidth() / 2 - transportW / 2);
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
        b.setBounds (fx, footer.getY() + 3, w, footer.getHeight() - 6);
        fx -= 6;
    };
    const bool hidden = settings.timelineHidden;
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
    timelineButton.setIcon (hidden ? ui::IconButton::Icon::TriRight : ui::IconButton::Icon::TriDown);

    setlistPanel.setBounds (r.removeFromLeft (SetlistPanel::preferredWidth));
    timeline.setVisible (! hidden);
    if (hidden)
    {
        // no timeline: big blocks to tap, and the rest to the mixer (taller faders)
        sectionBar.setBounds (r.removeFromTop (juce::jlimit (SectionBar::preferredHeight, 150, r.getHeight() / 4)).reduced (gutter, 0));
        // the timeline folded to one thin row: only its toggle, where the ruler's corner was
        const auto row = r.removeFromTop (TimelineComponent::rulerH);
        timelineButton.setBounds (row.withWidth (TimelineComponent::headerW).reduced (gutter, 2));
        mixer.setBounds (r);
    }
    else
    {
        sectionBar.setBounds (r.removeFromTop (SectionBar::preferredHeight).reduced (gutter, 0));
        mixer.setBounds (r.removeFromBottom (MixerComponent::preferredHeight));
        timeline.setBounds (r);
        // the toggle in the corner of the ruler (instead of the "BATTUTE" label)
        timelineButton.setBounds (timeline.getX() + gutter, timeline.getY() + 2, TimelineComponent::headerW - 2 * gutter, TimelineComponent::rulerH - 4);
    }
    timelineButton.toFront (false);
}

void MainComponent::setTimelineHidden (bool hidden)
{
    settings.timelineHidden = hidden;
    resized();
    repaint();
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (ui::col::bg);
    if (ui::glass)
    {
        // Equilibrio: a warm light from above, a cool one from below left (drawn once per size)
        if (glowImage.getWidth() != getWidth() || glowImage.getHeight() != getHeight())
        {
            glowImage = juce::Image (juce::Image::ARGB, juce::jmax (1, getWidth()), juce::jmax (1, getHeight()), true);
            juce::Graphics gi (glowImage);
            const float w = (float) getWidth(), h = (float) getHeight();
            juce::ColourGradient warm (ui::glowWarm.withAlpha (0.20f), w * 0.62f, -h * 0.12f,
                                       ui::glowWarm.withAlpha (0.0f), w * 0.62f + w * 0.42f, -h * 0.12f, true);
            gi.setGradientFill (warm);
            gi.fillAll();
            juce::ColourGradient cool (ui::glowCool.withAlpha (0.15f), w * 0.05f, h * 0.95f,
                                       ui::glowCool.withAlpha (0.0f), w * 0.05f + w * 0.38f, h * 0.95f, true);
            gi.setGradientFill (cool);
            gi.fillAll();
        }
        g.drawImageAt (glowImage, 0, 0);
    }

    const auto& song = engine.getSong();
    const double t = engine.positionSeconds();

    // header background
    g.setColour (ui::col::panel);
    g.fillRect (headerBounds());
    g.setColour (ui::col::line);
    g.fillRect (0, headerH - 1, getWidth(), 1);

    // tempo block
    const auto bpm = song.tempo.initialBpm();
    const juce::String bpmText = std::abs (bpm - std::round (bpm)) < 0.05 ? juce::String ((int) std::lround (bpm))
                                                                         : juce::String (bpm, 1);
    // the tempo in a box like the clock next to it (same height, same corners)
    g.setColour (draggingBpm ? ui::col::panelHi.brighter (0.15f) : ui::col::panelHi);
    g.fillRoundedRectangle (bpmArea().toFloat(), ui::corner (8.0f));
    if (bpmEditable()) // empty song: drag up/down or double click to change it
    {
        g.setColour (ui::col::textFaint);
        const float ax = (float) bpmArea().getRight() - 9.0f;
        juce::Path up, dn;
        up.addTriangle (ax - 3.5f, 23.0f, ax + 3.5f, 23.0f, ax, 18.0f);
        dn.addTriangle (ax - 3.5f, 31.0f, ax + 3.5f, 31.0f, ax, 36.0f);
        g.fillPath (up);
        g.fillPath (dn);
    }
    g.setColour (ui::col::text);
    g.setFont (ui::font (24.0f, true));
    g.drawText (bpmText, 12, 12, 80, 30, juce::Justification::centred, false);
    g.setColour (ui::col::line);
    g.fillRect (27, 43, 50, 1);
    g.setColour (ui::col::textDim);
    g.setFont (ui::font (14.0f, true));
    g.drawText (juce::String (song.tempo.timeSignature().numerator) + "/" + juce::String (song.tempo.timeSignature().denominator),
                12, 47, 80, 20, juce::Justification::centred, false);

    // clock block
    const double bar = song.tempo.secondsToBar (t);
    const int barInt = (int) std::floor (bar);
    const int beat = (int) std::floor ((bar - barInt) * song.tempo.beatsPerBar()) + 1;
    const double total = song.sections.empty() ? 0.0 : song.tempo.barToSeconds (song.totalBars());
    const double startSec = song.sections.empty() ? 0.0 : song.tempo.barToSeconds (song.sections.front().startBar);

    g.setColour (ui::col::panelHi);
    g.fillRoundedRectangle (100.0f, 10.0f, 218.0f, 60.0f, ui::corner (8.0f)); // 8 px after the tempo box
    g.setColour (ui::col::text);
    g.setFont (ui::mono (30.0f));
    g.drawText (formatClock (t), 112, 12, 200, 34, juce::Justification::centredLeft, false); // text 12 px in, like the title rows
    g.setColour (ui::col::textDim);
    g.setFont (ui::mono (11.5f));
    g.drawText ("BAR " + juce::String (barInt + 1) + "." + juce::String (beat)
                    + (total > 0.0 ? "   -" + formatShort (engine.remainingSeconds()) : juce::String()),
                112, 47, 198, 16, juce::Justification::centredLeft, false);
    juce::ignoreUnused (startSec);

    // title block
    const int titleX = 336;
    const int titleRight = rewindButton.getX() > 0 ? rewindButton.getX() - 16 : getWidth() - 400;
    g.setColour (ui::col::text);
    g.setFont (ui::font (21.0f, true));
    const juce::String title = song.title.empty() ? juce::String ("Nessun brano") : juce::String (song.title);
    g.drawText (title, titleX, 14, juce::jmax (80, titleRight - titleX), 28, juce::Justification::centredLeft, true);

    g.setColour (ui::col::textDim);
    g.setFont (ui::font (12.5f));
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
        sub << "   -   ";
    }
    sub << bpmText << " BPM";
    if (song.isEmpty()) sub << "   -   canzone vuota (click e pad)";
    else sub << "   -   " << juce::String (engine.numStems()) << " tracce";
    g.drawText (sub, titleX, 44, juce::jmax (80, titleRight - titleX), 18, juce::Justification::centredLeft, true);

    // live indicator
    if (engine.isPlaying())
    {
        g.setColour (engine.isFading() ? ui::col::warn : ui::col::accent);
        g.fillEllipse (titleX, 66.0f, 6.0f, 6.0f);
    }

    // footer
    const auto fb = footerBounds();
    g.setColour (ui::col::panel);
    g.fillRect (fb);
    g.setColour (ui::col::line);
    g.fillRect (fb.getX(), fb.getY(), fb.getWidth(), 1);
    g.setColour (ui::col::textDim);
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
    g.drawText (engine.deviceDescription() + (status.isNotEmpty() ? "     -     " + status : juce::String()),
                fb.getX() + 12, fb.getY(), fb.getWidth() - 320, fb.getHeight(), juce::Justification::centredLeft, true);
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
    setMouseCursor (! over ? juce::MouseCursor::NormalCursor
                           : bpmEditable() ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::PointingHandCursor);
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
    juce::PopupMenu meter;
    const auto ts = song.tempo.timeSignature();
    const std::pair<int, int> meters[] = { { 4, 4 }, { 3, 4 }, { 6, 8 }, { 2, 4 }, { 5, 4 }, { 7, 8 }, { 12, 8 } };
    for (int i = 0; i < (int) std::size (meters); ++i)
        meter.addItem (10 + i, juce::String (meters[i].first) + "/" + juce::String (meters[i].second), stopped,
                       ts.numerator == meters[i].first && ts.denominator == meters[i].second);
    m.addSubMenu ("Metrica (" + juce::String (ts.numerator) + "/" + juce::String (ts.denominator) + ")", meter, stopped);
    if (! stopped)
        m.addItem (3, "Ferma per cambiare", false);
    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (bpmArea())),
                     [safe] (int r)
    {
        if (safe == nullptr || r < 1 || r == 3 || safe->engine.isPlaying())
            return;
        static const std::pair<int, int> meters[] = { { 4, 4 }, { 3, 4 }, { 6, 8 }, { 2, 4 }, { 5, 4 }, { 7, 8 }, { 12, 8 } };
        auto& s = safe->engine.songForEditing();
        if (r == 1) s.halveTempo();
        else if (r == 2) s.doubleTempo();
        else if (r >= 10 && r < 10 + (int) std::size (meters)) s.setMeter (meters[r - 10].first, meters[r - 10].second);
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
    auto* w = new juce::AlertWindow ("Tempo", {}, juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("bpm", juce::String (engine.getSong().tempo.initialBpm(), 1).replace (".0", ""), "BPM:");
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

    if (k == juce::KeyPress::spaceKey)
    {
        togglePlay();
        return true;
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
        timeline.nudgeGrid (k.getKeyCode() == juce::KeyPress::rightKey ? step : -step);
        return true;
    }

    const auto c = k.getTextCharacter();
    if ((c == 'l' || c == 'L') && ! k.getModifiers().isCommandDown())
    {
        engine.toggleBlockLoop (engine.currentBlock()); // loop on/off for the block being played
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
    if (engine.isPlaying())
        engine.pause();
    else if (engine.isClickFirst())
    {
        if (engine.clickFirstArmed())
            engine.disarmClickFirstStart(); // Play again: not yet (the click goes on)
        else
            engine.armClickFirstStart(); // on the next downbeat
    }
    else
        engine.play();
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
    {
        // MIDI clock: the tempo of what is sounding (the next song once it has started on the second engine)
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

    if (! engine.isPlaying() && ! deckAudible())
    {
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
    if (autosaveTicks % 6 == 0)
        trackUndo();
    if (! engine.isPlaying() && pendingKeyVersion != -2)
    {
        const int v = pendingKeyVersion;
        pendingKeyVersion = -2;
        selectKeyVersion (v);
    }
    updateKeyButton();
    fadeButton.setOn (engine.isSequenceFaded());
    if (engine.generatedGuideActive() != lastGuideStrip) // arrangement on/off: the generated guide strip comes and goes
    {
        lastGuideStrip = engine.generatedGuideActive();
        mixer.rebuild();
    }
    if (++autosaveTicks >= 30) // about once a second: save what changed (title, mixer, structure...)
    {
        autosaveTicks = 0;
        logAudioHealth();
        syncCurrentSong();
        saveAppSettings();
    }
    setlistPanel.setCurrent (currentSongId, queuedSongId);
    mixer.tick(); // timeline and arrangement bar follow the screen refresh on their own (VBlank)

    const bool sounding = engine.isPlaying() || deckAudible();
    playButton.setIcon (sounding ? ui::IconButton::Icon::Pause : ui::IconButton::Icon::Play);
    {
        // click first: its button pulses on the beat; Play blinks while it waits for the downbeat
        const bool cf = engine.isClickFirst();
        const double ph = cf ? engine.clickFirstBeat() : 0.0;
        const bool onBeat = cf && ph - std::floor (ph) < 0.2;
        clickFirstButton.setOn (cf);
        clickFirstButton.setOnColour (onBeat ? ui::col::accent.brighter (0.6f) : ui::col::accent);
        playButton.setOn (sounding || (cf && engine.clickFirstArmed() && onBeat));
    }

    const double t = engine.positionSeconds();
    const juce::String key = formatClock (t) + (engine.isPlaying() ? "|p" : "|s") + (engine.isFading() ? "|f" : "|n");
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

    // keep the keyboard shortcuts working unless a dialog / text field has the focus
    if (juce::Component::getCurrentlyModalComponent() == nullptr && ! hasKeyboardFocus (true))
        if (auto* peer = getPeer())
            if (peer->isFocused())
                grabKeyboardFocus();
}

// ---------------------------------------------------------------------------------------------
// Menu and dialogs
// ---------------------------------------------------------------------------------------------

void MainComponent::addMidiClockMenu (juce::PopupMenu& m)
{
    juce::PopupMenu sub;
    const auto devices = juce::MidiOutput::getAvailableDevices();
    if (MidiClock::virtualPortSupported())
        sub.addItem ("Porta virtuale Sequenze", true, settings.midiClockVirtual,
                     [this] { settings.midiClockVirtual = ! settings.midiClockVirtual; applyMidiClock(); saveAppSettings(); });
    for (const auto& d : devices)
    {
        if (d.name == "Sequenze") continue; // our own virtual port
        const bool on = settings.midiClockOuts.contains (d.identifier);
        sub.addItem (d.name, true, on, [this, id = d.identifier, on]
        {
            if (on) settings.midiClockOuts.removeString (id); else settings.midiClockOuts.add (id);
            applyMidiClock();
            saveAppSettings();
        });
    }
    if (devices.isEmpty() && ! MidiClock::virtualPortSupported())
        sub.addItem ("Nessuna uscita MIDI", false, false, [] {});
    sub.addSeparator();
    sub.addItem ("Spento", settings.midiClockOuts.size() > 0 || settings.midiClockVirtual, false,
                 [this] { settings.midiClockOuts.clear(); settings.midiClockVirtual = false; applyMidiClock(); saveAppSettings(); });
    sub.addSeparator();
    juce::PopupMenu fix;
    for (int ms : { -20, -10, -5, 0, 5, 10, 20, 30 })
        fix.addItem ((ms > 0 ? "+" : "") + juce::String (ms) + " ms" + (ms == 0 ? "  (auto)" : ms < 0 ? "  prima" : "  dopo"), true, settings.midiClockOffsetMs == ms,
                     [this, ms] { settings.midiClockOffsetMs = ms; saveAppSettings(); });
    sub.addSubMenu ("Correzione", fix);
    juce::PopupMenu recv;
    for (int b : { 32, 64, 128, 256, 512 })
        recv.addItem (juce::String (b), true, settings.midiClockReceiverBuffer == b,
                      [this, b] { settings.midiClockReceiverBuffer = b; saveAppSettings(); });
    sub.addSubMenu ("Buffer di MainStage", recv);
    const auto open = midiClock.openNames();
    m.addSubMenu ("MIDI Clock" + (open.isEmpty() ? juce::String() : "  (" + open.joinIntoString (", ") + ")"), sub);
}

void MainComponent::showMenu()
{
    juce::PopupMenu m;
    m.addItem (30, juce::String ("Annulla") + "    (" + juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0).getTextDescriptionWithIcons() + ")", ! undoStack.empty() || changing);
    m.addItem (31, juce::String ("Ripeti") + "    (" + juce::KeyPress ('z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0).getTextDescriptionWithIcons() + ")", ! redoStack.empty());
    m.addSeparator();
    m.addItem (1, "Importa multitraccia...");
    m.addItem (2, "Canzone vuota...");
    {
        juce::PopupMenu pads;
        pads.addItem (50, "Cartella pad..." + (padSounds.empty() ? juce::String() : "   - " + juce::String ((int) padSounds.size()) + " suoni"));
        juce::PopupMenu base;
        for (const auto& [n, ps] : padSounds)
            base.addItem (600 + n, padSoundName (n), true, settings.padDefault == n);
        pads.addSubMenu ("Suono base", base, ! padSounds.empty());
        pads.addItem (3, "Carica un file per questa canzone...");
        m.addSubMenu ("Pad", pads);
    }
    {
        juce::PopupMenu skins;
        for (int k = 0; k < ui::skinCount; ++k)
            skins.addItem (70 + k, ui::skinName ((ui::Skin) k), true, settings.skin == k);
        m.addSubMenu ("Skin", skins);
    }
    m.addItem (51, "Ricollega file mancanti...");
    m.addItem (52, "Mostra diagnosi audio");
    m.addSeparator();
    const bool hasSong = currentSongId.isNotEmpty() && ! engine.getSong().isEmpty();
    m.addItem (6, "Rianalizza griglia (click) e struttura (guida)", hasSong && analyzer == nullptr);
    juce::PopupMenu lang;
    for (auto [id, code, name] : { std::tuple<int, const char*, const char*> { 20, "auto", "Automatica" },
                                   { 21, "en", "Inglese" }, { 22, "it", "Italiano" } })
        lang.addItem (id, name, true, settings.guideLanguage == code);
    m.addSubMenu ("Lingua della guida", lang);
    if (! GuideAnalyzer::speechRecognitionAvailable())
        m.addItem (7, "Riconoscimento guida non incluso in questa build", false);
    else if (GuideAnalyzer::defaultModelFile().existsAsFile())
        m.addItem (7, "Modello per la guida: installato", false, true);
    else
        m.addItem (7, "Scarica modello per la guida (" + juce::String (GuideAnalyzer::modelSizeMB) + " MB)...", modelDownload == nullptr);
    m.addSeparator();
    m.addItem (9, "Uscite: ogni traccia mono su un'uscita (1, 2, 3...)", hasSong);
    m.addSeparator();
    m.addItem (40, "Kit voce guida (cartella dei tuoi annunci)..." + juce::String (engine.hasGuideKit() ? "   - " + juce::String (engine.guideKitCues().size()) + " annunci" : juce::String()));
    m.addItem (41, "Guida generata in questa canzone", currentSongId.isNotEmpty(), engine.getSong().generatedGuide);
    addMidiClockMenu (m);
    m.addItem (4, "Impostazioni...");
    m.addItem (5, "Impostazioni audio...");
    m.addItem (8, "Apri cartella libreria");

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (menuButton), [this] (int r)
    {
        if (r >= 600 && r < 1000)
        {
            settings.padDefault = r - 600;
            saveAppSettings();
            applySongPad();
            return;
        }
        switch (r)
        {
            case 1: chooseFiles(); break;
            case 2: askEmptySong(); break;
            case 3: choosePad(); break;
            case 50: choosePadFolder(); break;
            case 51: chooseRelinkFolder(); break;
            case 70: case 71: case 72: settings.skin = r - 70; saveAppSettings(); setSkin (settings.skin); break;
            case 52: diagnosisFile().create(); diagnosisFile().revealToUser(); break;
            case 4: showSettings(); break;
            case 5: showAudioSettings(); break;
            case 6:
            {
                if (! engine.getSong().userEditedStructure) { startAnalysis (currentSongId, true); break; }
                auto opts = juce::MessageBoxOptions().withTitle ("Rianalizza")
                                .withMessage ("Hai gia' modificato la struttura di questa canzone. Vuoi sostituirla con quella letta dalla guida?")
                                .withButton ("Sostituisci").withButton ("Solo la griglia").withButton ("Annulla")
                                .withAssociatedComponent (this);
                juce::AlertWindow::showAsync (opts, [this] (int b)
                {
                    if (b == 1) engine.songForEditing().userEditedStructure = false;
                    if (b == 1 || b == 2) startAnalysis (currentSongId, true);
                });
                break;
            }
            case 7: downloadModel(); break;
            case 30: undo(); break;
            case 40: chooseGuideKit(); break;
            case 41:
                engine.setGeneratedGuide (! engine.getSong().generatedGuide);
                mixer.rebuild();
                if (engine.getSong().generatedGuide && ! engine.hasGuideKit())
                    chooseGuideKit();
                break;
            case 9:
            {
                const int numOut = engine.getNumOutputChannels();
                for (int i = 0; i < engine.numStems(); ++i)
                    engine.setStemMonoOutput (i, i % juce::jmax (1, numOut));
                mixer.rebuild();
                transientStatus = juce::String (engine.numStems()) + " tracce mono sulle uscite 1-" + juce::String (juce::jmin (engine.numStems(), numOut))
                                + (engine.numStems() > numOut ? " (la scheda ha solo " + juce::String (numOut) + " uscite: alcune condivise)" : juce::String());
                break;
            }
            case 31: redo(); break;
            case 8: library.rootFolder().startAsProcess(); break;
            case 20: settings.guideLanguage = "auto"; break;
            case 21: settings.guideLanguage = "en"; break;
            case 22: settings.guideLanguage = "it"; break;
            default: break;
        }
    });
}

void MainComponent::showSettings()
{
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new SettingsPanel (*this));
    o.dialogTitle = "Impostazioni";
    o.componentToCentreAround = this;
    o.dialogBackgroundColour = ui::col::bg;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

namespace
{
// Card, rate and buffer: only what is needed live, the buffer in the classic powers of two
class AudioSettingsPanel : public juce::Component, private juce::ChangeListener
{
public:
    explicit AudioSettingsPanel (juce::AudioDeviceManager& m) : dm (m)
    {
        for (auto* c : { &type, &device, &rate, &buffer })
        {
            addAndMakeVisible (*c);
            c->onChange = [this, c] { changed (c); };
        }
        note.setText ("Con MainStage: stessa frequenza nelle due app.\nBuffer di Sequenze: 512 o 1024.", juce::dontSendNotification);
        note.setColour (juce::Label::textColourId, ui::col::textDim);
        note.setFont (ui::font (13.0f));
        addAndMakeVisible (note);
        dm.addChangeListener (this);
        refresh();
        setSize (440, 250);
    }
    ~AudioSettingsPanel() override { dm.removeChangeListener (this); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (ui::col::bg);
        g.setColour (ui::col::textDim);
        g.setFont (ui::font (13.0f, true));
        int y = 20;
        for (auto* label : { "Driver", "Scheda", "Frequenza", "Buffer" })
        {
            if (juce::String (label) != "Driver" || type.isVisible())
            {
                g.drawText (label, 20, y, 100, 28, juce::Justification::centredLeft, false);
                y += 40;
            }
        }
    }

    void resized() override
    {
        int y = 20;
        for (auto* c : { &type, &device, &rate, &buffer })
        {
            if (! c->isVisible()) continue;
            c->setBounds (130, y, getWidth() - 150, 28);
            y += 40;
        }
        note.setBounds (20, y + 4, getWidth() - 40, 40);
    }

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }

    void refresh()
    {
        updating = true;
        type.clear (juce::dontSendNotification);
        const auto& types = dm.getAvailableDeviceTypes();
        for (int i = 0; i < types.size(); ++i)
            type.addItem (types[i]->getTypeName(), i + 1);
        type.setText (dm.getCurrentAudioDeviceType(), juce::dontSendNotification);
        type.setVisible (types.size() > 1); // Windows: ASIO / WASAPI...

        device.clear (juce::dontSendNotification);
        if (auto* t = dm.getCurrentDeviceTypeObject())
        {
            const auto names = t->getDeviceNames (false);
            for (int i = 0; i < names.size(); ++i)
                device.addItem (names[i], i + 1);
        }
        const auto setup = dm.getAudioDeviceSetup();
        device.setText (setup.outputDeviceName, juce::dontSendNotification);

        rate.clear (juce::dontSendNotification);
        buffer.clear (juce::dontSendNotification);
        if (auto* d = dm.getCurrentAudioDevice())
        {
            for (auto r : d->getAvailableSampleRates())
                rate.addItem (juce::String ((int) r) + " Hz", (int) r);
            rate.setSelectedId ((int) d->getCurrentSampleRate(), juce::dontSendNotification);

            const auto sizes = d->getAvailableBufferSizes();
            const double sr = d->getCurrentSampleRate();
            for (int b : { 32, 64, 128, 256, 512, 1024, 2048 })
                if (sizes.contains (b))
                    buffer.addItem (juce::String (b) + "  (" + juce::String (1000.0 * b / sr, 1).replaceCharacter ('.', ',') + " ms)", b);
            buffer.setSelectedId (d->getCurrentBufferSizeSamples(), juce::dontSendNotification);
        }
        updating = false;
        resized();
        repaint();
    }

    void changed (juce::ComboBox* c)
    {
        if (updating) return;
        if (c == &type)
        {
            dm.setCurrentAudioDeviceType (type.getText(), true);
            return;
        }
        auto setup = dm.getAudioDeviceSetup();
        if (c == &device)
        {
            setup.outputDeviceName = device.getText();
            setup.useDefaultOutputChannels = true; // every output of the card
        }
        if (c == &rate && rate.getSelectedId() > 0)     setup.sampleRate = rate.getSelectedId();
        if (c == &buffer && buffer.getSelectedId() > 0) setup.bufferSize = buffer.getSelectedId();
        const auto err = dm.setAudioDeviceSetup (setup, true);
        if (err.isNotEmpty())
            note.setText (err, juce::dontSendNotification);
    }

    juce::AudioDeviceManager& dm;
    juce::ComboBox type, device, rate, buffer;
    juce::Label note;
    bool updating = false;
};
} // namespace

void MainComponent::showAudioSettings()
{
    auto* selector = new AudioSettingsPanel (deviceManager);

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (selector);
    o.dialogTitle = "Impostazioni audio";
    o.componentToCentreAround = this;
    o.dialogBackgroundColour = ui::col::bg;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = false;
    o.launchAsync();
}

void MainComponent::chooseFiles()
{
    chooser = std::make_unique<juce::FileChooser> ("Scegli le tracce (WAV, MP3, FLAC, AIFF)", lastFolder, "*.wav;*.mp3;*.flac;*.aif;*.aiff;*.m4a");
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                            | juce::FileBrowserComponent::canSelectMultipleItems;

    chooser->launchAsync (chooserFlags, [this] (const juce::FileChooser& fc)
    {
        const auto files = fc.getResults();
        if (! files.isEmpty())
        {
            lastFolder = files.getReference (0).getParentDirectory();
            askSongDetails (files);
        }
    });
}

void MainComponent::askSongDetails (const juce::Array<juce::File>& files)
{
    auto* w = new juce::AlertWindow ("Nuovo brano",
                                     "BPM e battuta 1 vengono dalla traccia click, la struttura dalla guida: poi puoi allineare e modificare tutto in EDIT.\n"
                                     "Il BPM qui serve solo se il multitraccia non ha il click.",
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("title", lastFolder.getFileName(), "Titolo:");
    w->addTextEditor ("key", "", "Tonalita' (facoltativa):");
    w->addTextEditor ("bpm", "", "BPM se non c'e' il click:");
    w->addButton ("Apri", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    w->enterModalState (true,
                        juce::ModalCallbackFunction::create ([this, w, files] (int result)
                        {
                            if (result == 1)
                            {
                                loadSongFromFiles (files, w->getTextEditorContents ("title"),
                                                   w->getTextEditorContents ("bpm").getDoubleValue(), 0.0,
                                                   w->getTextEditorContents ("key").trim());
                            }
                        }),
                        true);
}

void MainComponent::askEmptySong()
{
    auto* w = new juce::AlertWindow ("Canzone vuota", "Solo BPM, click e pad: dai un nome al brano che devi suonare.",
                                     juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("title", "Nuovo brano", "Titolo:");
    w->addTextEditor ("bpm", juce::String (settings.lastBpm), "BPM:");
    w->addButton ("Crea", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    w->enterModalState (true,
                        juce::ModalCallbackFunction::create ([this, w] (int result)
                        {
                            if (result == 1)
                                loadEmptySong (w->getTextEditorContents ("title"),
                                               w->getTextEditorContents ("bpm").getDoubleValue());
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
    const int first = (int) std::floor (song.tempo.secondsToBar (0.0) + 1e-6);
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

juce::String MainComponent::loadSongFromFiles (const juce::Array<juce::File>& files, const juce::String& title,
                                               double bpm, double firstBarSeconds, const juce::String& key)
{
    bpm = juce::jlimit (30.0, 300.0, bpm > 0.0 ? bpm : 120.0);
    firstBarSeconds = juce::jmax (0.0, firstBarSeconds);

    pbc::Song song;
    song.title = (title.trim().isEmpty() ? juce::String ("Nuovo brano") : title.trim()).toStdString();
    song.tempo = pbc::TempoMap (bpm, { 4, 4 }, firstBarSeconds);
    song.key = key.toStdString();

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    for (const auto& f : files)
    {
        pbc::Track t;
        t.name = f.getFileNameWithoutExtension().toStdString();
        t.file = f.getFullPathName().toStdString();
        t.outputPair = 0; // all stems to outputs 1-2 until routed in the mixer (saved with the song)
        t.role = (int) pbc::guessTrackRole (t.name); // click / guide / drums / vocals / music
        song.tracks.push_back (t);

        if (std::unique_ptr<juce::AudioFormatReader> r { fm.createReaderFor (f) })
            song.lengthSeconds = juce::jmax (song.lengthSeconds, (double) r->lengthInSamples / r->sampleRate);
    }
    // stems in a sensible order: click and guide first (like the original app)
    std::stable_sort (song.tracks.begin(), song.tracks.end(), [] (const pbc::Track& x, const pbc::Track& y)
    {
        auto rank = [] (int role) { return role == (int) pbc::TrackRole::Click ? 0 : role == (int) pbc::TrackRole::Guide ? 1 : 2; };
        return rank (x.role) < rank (y.role);
    });
    buildDefaultSections (song);

    const auto id = addToLibrary (song);
    loadSongById (id);
    startAnalysis (id);
    return id;
}

void MainComponent::loadEmptySong (const juce::String& title, double bpm)
{
    bpm = juce::jlimit (30.0, 300.0, bpm > 0.0 ? bpm : 100.0);
    settings.lastBpm = bpm;

    pbc::Song song;
    song.title = (title.trim().isEmpty() ? juce::String ("Nuova canzone") : title.trim()).toStdString();
    song.tempo = pbc::TempoMap (bpm, { 4, 4 }, 0.0);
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
    if (id == currentSongId)
    {
        queuedSongId.clear();
        return;
    }
    if (engine.isPlaying() || (deckAudible() && id != deckSongId))
    {
        queuedSongId = id; // loads as soon as the current song stops
        transientStatus = "Prossima: " + juce::String (ls->song.title) + " (parte quando fermi)";
        setlistPanel.setCurrent (currentSongId, queuedSongId);
        return;
    }

    syncCurrentSong();
    pendingAnalysis.reset();
    peakBuilder.reset();

    const pbc::Song song = ls->song;
    const auto result = engine.loadSong (song, lastFolder);
    currentSongId = id;
    queuedSongId.clear();
    ++songSerial;
    transientStatus = result.ok ? juce::String() : result.message;
    if (! result.ok)
    {
        logDiagnosis ("non caricata: " + juce::String (song.title) + " - " + result.message);
        if (const int missing = countMissingFiles (song); missing > 0)
            offerRelink (id, missing);
    }
    engine.setClickEnabled (song.clickEnabledByDefault()); // multitracks carry their own click: opt in from the mixer (saved per song)
    afterSongLoaded (result.message, result.ok, song.isEmpty());
    timeline.setClickOnsets (clickOnsets.count (id) ? clickOnsets[id] : std::vector<double>());
    timeline.zoomToFit();
    resetUndo();
    mixer.rebuild(); // the generated guide strip depends on the song
    if (result.ok && ! song.isEmpty())
        startPeaks (engine.getSong());
    setlistPanel.setCurrent (currentSongId, queuedSongId);
    saveAppSettings();

    if (! song.analysed && ! song.isEmpty())
        startAnalysis (id);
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
        text = (song.currentKey().empty() ? juce::String ("TONO") : juce::String (song.currentKey()))
             + "  " + (st > 0 ? "+" : "") + juce::String (st);
    }
    else
        text = song.currentKey().empty() ? juce::String ("TONO") : "TONO " + juce::String (song.currentKey());
    keyButton.setText (text);
    keyButton.setOn (song.activeVersion >= 0);
    keyButton.setEnabled (! song.isEmpty() && currentSongId.isNotEmpty());
}

void MainComponent::showKeyMenu()
{
    const auto& song = engine.getSong();
    if (song.isEmpty())
        return;
    const juce::String original (song.key);
    const bool busy = transposer != nullptr;

    juce::PopupMenu m;
    m.addSectionHeader ("TONALITA'");
    m.addItem (1, (original.isEmpty() ? juce::String ("Originale") : original + "   (originale)"), true, song.activeVersion < 0);
    for (size_t i = 0; i < song.versions.size(); ++i)
    {
        const auto& v = song.versions[i];
        juce::String t (v.key);
        t << (v.generated ? juce::String ("   (") + (v.semitones > 0 ? "+" : "") + juce::String (v.semitones) + ")" : juce::String ("   (file)"));
        m.addItem (10 + (int) i, t, true, song.activeVersion == (int) i);
    }

    m.addSeparator();
    m.addSectionHeader (busy ? "TRASPONI  (in preparazione: " + juce::String (juce::roundToInt (transposer->progress() * 100.0f)) + "%)"
                             : juce::String ("TRASPONI  (si prepara in 1-3 minuti, poi suona come un file normale)"));
    auto addSt = [&] (int st)
    {
        juce::String t = (st > 0 ? "+" : "") + juce::String (st);
        if (original.isNotEmpty()) t << "    " << juce::String (pbc::transposeKeyName (song.key, st));
        bool ready = false;
        for (const auto& v : song.versions) if (v.generated && v.semitones == st) ready = true;
        if (ready) t << "    - pronta";
        m.addItem (100 + st, t, ready || ! busy);
    };
    for (int st = 1; st <= 6; ++st) addSt (st);
    m.addSeparator();
    for (int st = -1; st >= -6; --st) addSt (st);

    bool anyGenerated = false;
    for (const auto& v : song.versions) anyGenerated |= v.generated;
    m.addSeparator();
    if (busy) m.addItem (3, "Annulla la preparazione");
    m.addItem (2, "Elimina versioni trasposte (libera spazio)", anyGenerated && ! engine.isPlaying());

    juce::Component::SafePointer<MainComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (keyButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        const auto& s = self.engine.getSong();
        if (r == 1) self.selectKeyVersion (-1);
        else if (r == 2) self.deleteGeneratedVersions();
        else if (r == 3) { self.transposer.reset(); self.transposeLabel.clear(); self.autoSelectSongId.clear(); self.transientStatus = "Preparazione annullata"; }
        else if (r >= 10 && r < 50) self.selectKeyVersion (r - 10);
        else if (r >= 94 && r <= 106)
        {
            const int st = r - 100;
            for (size_t i = 0; i < s.versions.size(); ++i)
                if (s.versions[i].generated && s.versions[i].semitones == st)
                {
                    self.selectKeyVersion ((int) i);
                    return;
                }
            self.autoSelectSongId = self.currentSongId;
            self.autoSelectSemitones = st;
            self.startTranspose (st);
        }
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
        if (role == pbc::TrackRole::Click && ! click.existsAsFile()) click = f;
        if (role == pbc::TrackRole::Guide && ! guide.existsAsFile()) guide = f;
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
    analyzer->startThread (juce::Thread::Priority::low);
}

juce::String MainComponent::applyAnalysisToSong (pbc::Song& song, const GuideAnalyzer::Result& r)
{
    juce::StringArray msg;
    if (r.gridOk)
    {
        song.tempo = pbc::tempoMapFromGrid (r.grid);
        juce::String g = "griglia dal click " + juce::String (r.grid.bpm, 1) + " BPM "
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
            const auto marks = pbc::cueMarksFromWords (r.words, song.tempo);
            structured = pbc::applyCueStructure (song, marks);
            msg.add (structured ? "struttura dalla guida: " + juce::String ((int) song.sections.size()) + " parti"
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

    clickOnsets[r.songId] = r.onsets;

    if (r.songId == currentSongId)
    {
        if (engine.isPlaying())
        {
            pendingAnalysis = std::make_unique<GuideAnalyzer::Result> (std::move (r)); // never move the grid under a live song
            return;
        }
        const auto message = applyAnalysisToSong (engine.songForEditing(), r);
        engine.notifyStructureChanged();
        timeline.setClickOnsets (r.onsets);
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
    o->setProperty ("clickSubdivision", settings.clickSubdivision);
    o->setProperty ("clickSound", settings.clickSound);
    o->setProperty ("clickBaseChosen", true);
    o->setProperty ("clickAuto", settings.clickAuto);
    o->setProperty ("skin", settings.skin);
    o->setProperty ("clickAccentOn", settings.clickAccentOn);
    o->setProperty ("timelineHidden", settings.timelineHidden);
    o->setProperty ("midiClockOuts", settings.midiClockOuts.joinIntoString ("\n"));
    o->setProperty ("midiClockVirtual", settings.midiClockVirtual);
    o->setProperty ("midiClockOffsetMs", settings.midiClockOffsetMs);
    o->setProperty ("midiClockReceiverBuffer", settings.midiClockReceiverBuffer);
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
        if (settings.skin != 0)
            setSkin (settings.skin);
        if (! (bool) get ("clickBaseChosen", false))
            settings.clickSound = pbc::ClickBase; // the recorded click is the sound to start from (once: then it is your choice)
        settings.clickAccentOn = (bool) get ("clickAccentOn", settings.clickAccentOn);
        settings.timelineHidden = (bool) get ("timelineHidden", settings.timelineHidden);
        settings.midiClockOuts = juce::StringArray::fromLines (get ("midiClockOuts", juce::String()).toString());
        settings.midiClockOuts.removeEmptyStrings();
        settings.midiClockVirtual = (bool) get ("midiClockVirtual", settings.midiClockVirtual);
        settings.midiClockOffsetMs = (int) get ("midiClockOffsetMs", settings.midiClockOffsetMs);
        settings.midiClockReceiverBuffer = (int) get ("midiClockReceiverBuffer", settings.midiClockReceiverBuffer);
        applyClickLevels();
        engine.setGuideChannel (settings.guideChannel);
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

    // loudness is measured for every stem, so changing a stem's role later needs no new analysis
    std::vector<bool> measure (trackIndexes.size(), true);
    const int serial = songSerial;

    juce::Component::SafePointer<MainComponent> safe (this);
    peakBuilder = std::make_unique<PeakBuilder> (paths, measure, [safe, trackIndexes, serial] (StemPeaks data, std::vector<StemLoudness> loud)
    {
        juce::MessageManager::callAsync ([safe, data = std::move (data), loud = std::move (loud), trackIndexes, serial]() mutable
        {
            if (safe == nullptr || safe->songSerial != serial)
                return;
            for (size_t k = 0; k < loud.size() && k < trackIndexes.size(); ++k)
                safe->engine.setTrackLoudness (trackIndexes[k], loud[k].lufs, loud[k].truePeak);
            safe->mixer.refreshLabels();
            safe->timeline.setStemPeaks (std::move (data));
        });
    });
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
            auto deck = std::make_unique<AudioEngine> (deviceManager);
            deck->copySettingsFrom (engine);
            const auto& ns = library.findSong (nextId)->song;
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
            if (currentSongId != deckSongId) { retireDeck(); break; }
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
    auto* w = new juce::AlertWindow ("Rinomina traccia", {}, juce::MessageBoxIconType::NoIcon, this);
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

void MainComponent::askRemoveTrack (int index)
{
    const auto& song = engine.getSong();
    if (engine.isPlaying() || index < 0 || (size_t) index >= song.tracks.size())
        return;
    const juce::String name (song.tracks[(size_t) index].name);
    juce::Component::SafePointer<MainComponent> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Rimuovere \"" + name + "\"?",
        "Il file sul disco resta. Cmd+Z per annullare.",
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
    if (engine.isPlaying())
    {
        pendingKeyVersion = versionIndex; // never swap the audio under a live song
        transientStatus = "La tonalita' cambia quando fermi la riproduzione";
        return false;
    }
    auto& song = engine.songForEditing();
    if (versionIndex >= (int) song.versions.size())
        return false;
    if (song.activeVersion == versionIndex)
        return true;
    song.activeVersion = versionIndex;
    reloadCurrentSong ("Key " + juce::String (song.currentKey()));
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

        auto* w = new juce::AlertWindow ("Nuova tonalita'", "Che tonalita' sono questi file? (es. E, F#m, Bb)",
                                         juce::MessageBoxIconType::NoIcon);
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

void MainComponent::startTranspose (int semitones)
{
    const auto& song = engine.getSong();
    if (transposer != nullptr || song.isEmpty() || semitones == 0)
        return;

    for (const auto& v : song.versions)
        if (v.generated && v.semitones == semitones)
        {
            transientStatus = "Questa versione esiste gia'";
            return;
        }

    const auto keyName = song.key.empty() ? juce::String (semitones > 0 ? "+" : "") + juce::String (semitones)
                                          : juce::String (pbc::transposeKeyName (song.key, semitones));
    const auto folder = transposeCacheFolder().getChildFile (
        juce::File::createLegalFileName (juce::String (song.title) + " [" + (semitones > 0 ? "+" : "") + juce::String (semitones) + "]"));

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
    transposeSongId = currentSongId;
    juce::Component::SafePointer<MainComponent> safe (this);
    transposeLabel = "Trasposizione in " + keyName;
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
    if (target == &librarySong)
        library.updateSong (transposeSongId, librarySong);
    transientStatus = "Versione in " + juce::String (v.key) + " pronta";
    if (target != &librarySong && autoSelectSongId == currentSongId && autoSelectSemitones == semitones)
        selectKeyVersion ((int) song.versions.size() - 1); // while playing: as soon as it stops
    autoSelectSongId.clear();
}

void MainComponent::deleteGeneratedVersions()
{
    if (engine.isPlaying())
    {
        transientStatus = "Ferma la riproduzione prima di eliminare le versioni";
        return;
    }
    transposer.reset(); // cancels a running render (its folder is removed)

    auto& song = engine.songForEditing();
    const bool activeWasGenerated = song.activeVersion >= 0 && song.versions[(size_t) song.activeVersion].generated;
    std::vector<pbc::KeyVersion> kept;
    int newActive = -1, removed = 0;
    for (size_t i = 0; i < song.versions.size(); ++i)
    {
        if (song.versions[i].generated)
        {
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
    song.tempo.setInitialBpm (bpm);
    song.tempo.setFirstBarSeconds (firstBarSeconds);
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
    m.addSectionHeader ("CLICK");
    m.addSubMenu ("Suono: " + juce::String (pbc::clickSoundName (settings.clickSound)), sounds);
    m.addItem (2, "Accento sul primo battito", true, settings.clickAccentOn);
    m.addItem (3, "Tace dove suona il click della base", true, settings.clickAuto);
    m.addSeparator();
    m.addSectionHeader ("SUDDIVISIONE");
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

void MainComponent::scanPadFolder()
{
    padSounds.clear();
    const juce::File root (settings.padFolder);
    if (settings.padFolder.isEmpty() || ! root.isDirectory())
        return;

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
            if (n <= 0)
                continue;
            auto& ps = padSounds[n];
            if (ps.files[(size_t) pitch] == juce::File())
                ps.files[(size_t) pitch] = f;
            if (ps.label.isEmpty())
                ps.label = juce::String (pbc::padSoundLabel (f.getFileName().toStdString()));
        }
    }
    if (! padSounds.empty() && padSounds.count (settings.padDefault) == 0)
        settings.padDefault = padSounds.begin()->first;
}

juce::String MainComponent::padSoundName (int sound) const
{
    const auto it = padSounds.find (sound);
    if (it == padSounds.end())
        return {};
    return juce::String (sound).paddedLeft ('0', 2) + "  " + it->second.label;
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
        const auto previous = settings.padFolder;
        settings.padFolder = folder.getFullPathName();
        scanPadFolder();
        if (padSounds.empty())
        {
            settings.padFolder = previous;
            scanPadFolder();
            transientStatus = "Nessun pad trovato: servono cartelle C, C#, D... con file numerati (01, 02...)";
            return;
        }
        transientStatus = "Pad: " + juce::String ((int) padSounds.size()) + " suoni in 12 tonalita'";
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
        if (file.existsAsFile())
            return PadPick::File;
    }
    if (padSounds.empty())
        return song.padSound < 0 ? PadPick::None : PadPick::Keep; // no folder: the pad loaded by hand stays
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

    auto it = padSounds.find (song.padSound > 0 ? song.padSound : settings.padDefault);
    if (it == padSounds.end())
        it = padSounds.begin();
    file = it->second.files[(size_t) pitch];
    return file.existsAsFile() ? PadPick::File : PadPick::None;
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
                sound.addItem ("Base:  " + owner.padSoundName (owner.settings.padDefault), 1);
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
        if (! resolveSongPath (path).existsAsFile())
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
                       .withIconType (juce::MessageBoxIconType::WarningIcon)
                       .withTitle ("File non trovati")
                       .withMessage (juce::String (missing) + (missing == 1 ? " file di \"" : " file di \"") + title
                                     + "\" non si trovano.\nForse sono su un disco non collegato o in una cartella spostata.\n\n"
                                       "Scegli la cartella dove sono ora: Sequenze li ritrova per nome (anche per le altre canzoni).")
                       .withButton ("Cerca cartella...")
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
    if (sounding != diagWasSounding)
    {
        diagWasSounding = sounding;
        logDiagnosis ((sounding ? "play: " : "stop: ") + song + "  cpu " + juce::String (juce::roundToInt (cpu * 100)) + "%");
    }
}

// ---------------------------------------------------------------------------------------------
// Skins: colours, corners and type for the whole window, at once
// ---------------------------------------------------------------------------------------------

void MainComponent::setSkin (int skin)
{
    ui::applySkin ((ui::Skin) skin);
    glowImage = {};
    for (juce::Component* c : { (juce::Component*) &timeline, (juce::Component*) &sectionBar, (juce::Component*) &mixer })
        c->setOpaque (! ui::glass); // glass: what is behind shows through
    if (auto* lf = dynamic_cast<ui::LookAndFeel*> (&juce::LookAndFeel::getDefaultLookAndFeel()))
        lf->refreshColours();
    if (auto* top = getTopLevelComponent())
        top->sendLookAndFeelChange();
    mixer.rebuild();
    resized();
    repaint();
}
