#include "MixerComponent.h"

namespace
{
juce::StringArray pairNames (int numOut)
{
    juce::StringArray a;
    for (int p = 0; p < juce::jmax (1, numOut / 2); ++p)
        a.add (juce::String (p * 2 + 1) + "-" + juce::String (p * 2 + 2));
    return a;
}

juce::StringArray monoNames (int numOut)
{
    juce::StringArray a;
    for (int i = 0; i < juce::jmax (2, numOut); ++i)
        a.add (juce::String (i + 1));
    return a;
}
} // namespace

// ---------------------------------------------------------------------------------------------
// MixerStrip
// ---------------------------------------------------------------------------------------------

MixerStrip::MixerStrip (const Config& c) : cfg (c)
{
    addAndMakeVisible (fader);
    addAndMakeVisible (meter);
    if (cfg.hasMoreButton)
    {
        moreButton = std::make_unique<ui::IconButton> (ui::IconButton::Icon::None, juce::String (juce::CharPointer_UTF8 ("\xe2\x80\xa2\xe2\x80\xa2\xe2\x80\xa2")));
        moreButton->setFontSize (9.0f);
        moreButton->setBare (ui::board());
        moreButton->onClick = [this] { if (onMore) onMore (*moreButton); };
        addAndMakeVisible (*moreButton);
    }
    fader.setAccent (cfg.accent);
    fader.setDb (cfg.initialDb, false);
    dbString = ui::dbText (cfg.initialDb);

    fader.onValueChange = [this] (float db)
    {
        dbString = ui::dbText (db);
        repaint (0, 0, getWidth(), 22);
        if (onGain)
            onGain (db <= -59.5f ? -100.0f : db);
    };

    if (cfg.hasMute)
    {
        addAndMakeVisible (muteButton);
        muteButton.setToggleable (true);
        muteButton.setOnColour (ui::col::mute);
        if (ui::board()) { muteButton.setFontSize (11.0f); soloButton.setFontSize (11.0f); }
        muteButton.setSolidOn (true);
        soloButton.setSolidOn (true);
        muteButton.onClick = [this] { if (onMute) onMute (muteButton.isOn()); };
    }
    if (cfg.hasSolo)
    {
        addAndMakeVisible (soloButton);
        soloButton.setToggleable (true);
        soloButton.setOnColour (ui::col::solo);
        soloButton.onClick = [this] { if (onSolo) onSolo (soloButton.isOn()); };
    }
    if (cfg.hasOutput)
    {
        addAndMakeVisible (outputBox);
        for (int i = 0; i < cfg.outputs.size(); ++i)
            outputBox.addItem (cfg.outputs[i], i + 1); // "1-2", "3-4"... (strips are narrow)
        outputBox.setSelectedId (cfg.outputIndex + 1, juce::dontSendNotification);
        outputBox.setJustificationType (juce::Justification::centred);
        outputBox.setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
        outputBox.setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
        outputBox.setColour (juce::ComboBox::textColourId, ui::col::textDim);
        outputBox.setColour (juce::ComboBox::arrowColourId, ui::col::textFaint);
        outputBox.onChange = [this] { if (onOutput) onOutput (outputBox.getSelectedId() - 1); };
    }
}

// The board: value, fader, meter, M and S as two discs, name. Everything on the axis of the slot.
void MixerStrip::layoutBoard()
{
    const int c = getWidth() / 2, h = getHeight();
    const int d = ui::metrics.small ? 26 : 28;
    int y = h - nameRowsH - 6;            // M and S end here
    if (cfg.hasOutput && ! cfg.master)
    {
        outputBox.setBounds (c - 30, h - nameRowsH - 26, 64, 24);
        y -= 24;
    }
    else if (cfg.outputRow) y -= 24;
    const bool both = cfg.hasMute && cfg.hasSolo;
    muteButton.setBounds (both ? c - 1 - d : c - d / 2 + 2, y - d, d, d);
    soloButton.setBounds (c + 5, y - d, d, d);
    const int top = ui::metrics.small ? 16 : 22, bottom = y - d + (ui::metrics.small ? 6 : -2); // (half a cap is empty at both ends)
    fader.setMain (cfg.master);
    fader.setBounds (c - 42, top, 55, juce::jmax (40, bottom - top));
    meter.setBounds (ui::Fader::travel (fader.getBounds()).withX (c + 18).withWidth (10));
    if (moreButton != nullptr) moreButton->setBounds (c + 16, h - nameRowsH - 4, 30, 24);
}

void MixerStrip::paintBoard (juce::Graphics& g)
{
    if (! ui::glass) g.fillAll (ui::col::bg);
    if (g.getClipBounds().getY() < 26)
    {
        g.setFont (ui::px (12.0f, 600));
        g.setColour (std::abs (fader.getDb()) < 0.05f ? ui::col::textDim : ui::col::accent);
        g.drawText (dbString, 0, ui::metrics.small ? 2 : 6, getWidth(), 16, juce::Justification::centred, false);
    }
    if (g.getClipBounds().getBottom() < getHeight() - nameRowsH) return;
    const int y = getHeight() - nameRowsH;
    g.setColour (ui::col::text);
    g.setFont (ui::px (11.0f, 700));
    g.drawText (cfg.name, juce::Rectangle<int> (2, y, getWidth() - 4, 15), juce::Justification::centred, true);
    if (cfg.sub.trim().isNotEmpty())
    {
        g.setColour (subColour);
        g.setFont (ui::px (10.0f, 500));
        g.drawText (cfg.sub, juce::Rectangle<int> (2, y + (ui::metrics.small ? 14 : 15), getWidth() - 4, 14), juce::Justification::centred, true);
    }
}

void MixerStrip::paint (juce::Graphics& g)
{
    if (ui::board()) { paintBoard (g); return; }
    auto r = getLocalBounds();
    if (! ui::glass) // glass: the strips sit on the mixer's own pane
    {
        g.setColour (ui::col::panel);
        g.fillRect (r);
    }
    // no boxes and no lines between the tracks: only the app's own strips are set apart
    if (cfg.lineBefore)
    {
        g.setColour (ui::col::line);
        g.fillRect (0, 10, 1, r.getHeight() - 20);
    }
    if (g.getClipBounds().getY() < 22)
    {
        g.setFont (ui::mono (11.0f));
        g.setColour (std::abs (fader.getDb()) < 0.05f ? ui::col::textFaint : ui::col::text); // 0 dB: nothing to say
        g.drawText (dbString, 0, 4, getWidth(), 18, juce::Justification::centred, false);
    }
    if (g.getClipBounds().getBottom() < getHeight() - nameRowsH)
        return; // only a meter moved

    // name and second line sit on the same rows in every strip
    auto nameArea = juce::Rectangle<int> (3, getHeight() - nameRowsH + 2, getWidth() - 6, 15);
    g.setColour (cfg.master ? ui::col::text : ui::col::text.withAlpha (0.92f));
    g.setFont (ui::font (11.5f, true));
    g.drawText (cfg.name, nameArea, juce::Justification::centred, true);
    if (cfg.sub.trim().isNotEmpty())
    {
        g.setColour (subColour);
        g.setFont (ui::font (10.5f));
        g.drawText (cfg.sub, nameArea.translated (0, 15), juce::Justification::centred, true);
    }
}

void MixerStrip::mouseDown (const juce::MouseEvent& e)
{
    nameDown = e.getPosition().y > getHeight() - nameRowsH;
    nameDragging = false;
}

void MixerStrip::mouseDrag (const juce::MouseEvent& e)
{
    if (! nameDown || onNameDragged == nullptr)
        return;
    if (! nameDragging && std::abs (e.getDistanceFromDragStartX()) > 8)
    {
        nameDragging = true;
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }
    if (nameDragging)
        onNameDragged (getX() + e.getPosition().x);
}

void MixerStrip::mouseUp (const juce::MouseEvent& e)
{
    if (nameDragging)
    {
        nameDragging = nameDown = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        if (onNameDropped) onNameDropped (getX() + e.getPosition().x);
        return;
    }
    if (nameDown && onNameClicked && e.getPosition().y > getHeight() - nameRowsH)
        onNameClicked();
    nameDown = false;
}

void MixerStrip::resized()
{
    if (ui::board()) { layoutBoard(); return; }
    // the same rows in every strip: value, fader + meter, mute/solo, output, name
    auto r = getLocalBounds().reduced (4, 0);
    if (moreButton != nullptr)
        moreButton->setBounds (getWidth() / 2 - 20, getHeight() - nameRowsH + 17, 40, 24); // under the name, centred
    r.removeFromTop (26);
    r.removeFromBottom (nameRowsH);

    auto outRow = r.removeFromBottom (24);
    if (cfg.master)
    {
        // master: no output, the fader runs down to the mute, which sits right above the name
        muteButton.setBounds (outRow.reduced (10, 0));
        r.removeFromBottom (6);
    }
    else
    {
        if (cfg.hasOutput)
            outputBox.setBounds (outRow.reduced (2, 0));
        else
            r.setBottom (outRow.getBottom()); // nothing to choose: the room goes to the fader
        r.removeFromBottom (4);
        auto row = r.removeFromBottom (24);
        if (cfg.hasMute && cfg.hasSolo)
        {
            muteButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
            soloButton.setBounds (row.reduced (2, 0));
        }
        else if (cfg.hasMute)
            muteButton.setBounds (row.reduced (10, 0));
        r.removeFromBottom (6);
    }

    // fader and meter as one centred group, the meter close to the cap
    const int faderW = 48, gap = 1, meterW = 13;
    r = r.withSizeKeepingCentre (faderW + gap + meterW, r.getHeight()).translated (3, 0);
    auto meterCol = r.removeFromRight (meterW);
    r.removeFromRight (gap);
    fader.setBounds (r);
    // the meter spans exactly the fader's travel: 0 dB on the meter sits next to the cap's top range
    meter.setBounds (ui::Fader::travel (r).withX (meterCol.getX()).withWidth (meterCol.getWidth()));
}

// ---------------------------------------------------------------------------------------------
// MixerComponent
// ---------------------------------------------------------------------------------------------

MixerComponent::MixerComponent (AudioEngine& e) : engine (e)
{
    setOpaque (true);
    viewport.setViewedComponent (&container, false);
    container.addChildComponent (dropMarker);
    dropMarker.setInterceptsMouseClicks (false, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);
    rebuild();
}

void MixerComponent::paint (juce::Graphics& g)
{
    if (ui::board()) { if (! ui::glass) g.fillAll (ui::col::bg); return; } // glass: the card is drawn behind
    g.fillAll (ui::col::panel);
}

void MixerComponent::rebuild()
{
    shownOutputs = engine.getNumOutputChannels();
    stemStrips.clear();
    loopStrips.clear();
    clickStrip.reset();
    guideStrip.reset();
    padStrip.reset();
    masterStrip.reset();
    // Click, Guide, Pad: the levels saved with the song; Master: the same for every song
    {
        const auto& sg = engine.getSong();
        clickDb = sg.clickGainDb;
        clickMuted = ! sg.clickEnabledByDefault();
        guideDb = sg.guideGainDb;
        guideMuted = sg.guideMuted;
        padDb = sg.padGainDb;
        padMuted = sg.padMuted;
        engine.setClickGainDb (clickDb);
        engine.setClickEnabled (! clickMuted);
        engine.setGuideGainDb (guideDb);
        engine.setGuideMuted (guideMuted);
    }

    // a card with one pair of outputs has nothing to route: the selectors stay away
    // (they come back if a track of this song is sent somewhere else)
    bool routing = alwaysRouting || engine.getNumOutputChannels() > 2 || engine.getClickChannel() != 0 || engine.getPadOutputPair() > 0;
    for (int i = 0; i < engine.numStems(); ++i)
        routing = routing || engine.stemMonoOutput (i) >= 0 || engine.stemOutputPair (i) > 0;

    for (int i = 0; i < engine.numStems(); ++i)
    {
        MixerStrip::Config c;
        c.hasOutput = routing;
        c.name = engine.stemName (i);
        // outputs: single (mono) outputs first, then stereo pairs
        const int numOut = engine.getNumOutputChannels();
        const auto monos = monoNames (numOut);
        c.outputs = monos;
        c.outputs.addArray (pairNames (numOut)); // "3" = mono on out 3, "3-4" = stereo
        c.outputIndex = engine.stemMonoOutput (i) >= 0 ? juce::jmin (engine.stemMonoOutput (i), monos.size() - 1)
                                                       : juce::jmin (monos.size() + engine.stemOutputPair (i), c.outputs.size() - 1);
        c.initialDb = engine.stemGainDb (i);
        c.sub = " ";
        auto* strip = stemStrips.add (new MixerStrip (c));
        container.addAndMakeVisible (strip);
        strip->setMuted (engine.isStemMuted (i));
        strip->setSolo (engine.isStemSolo (i));
        strip->onNameDragged = [this, i] (int x)
        {
            const int to = dropIndexFor (x);
            dropMarker.setBounds (to * pitch() - 2, 0, 4, container.getHeight());
            dropMarker.setVisible (true);
            dropMarker.toFront (false);
            stemStrips[i]->setAlpha (0.45f);
        };
        strip->onNameDropped = [this, i] (int x)
        {
            dropMarker.setVisible (false);
            stemStrips[i]->setAlpha (1.0f);
            int to = dropIndexFor (x);
            if (to > i) --to; // the gap it leaves
            if (to != i && onMoveTrack) onMoveTrack (i, to);
        };
        strip->onNameClicked = [this, i]
        {
            juce::PopupMenu m;
            m.addSectionHeader ("Tipo di traccia");
            for (auto r : { pbc::TrackRole::Music, pbc::TrackRole::Vocals, pbc::TrackRole::Drums,
                            pbc::TrackRole::Click, pbc::TrackRole::Guide })
                m.addItem ((int) r + 1, pbc::trackRoleName (r), true, engine.stemRole (i) == (int) r);
            if (engine.stemRole (i) == (int) pbc::TrackRole::Guide)
            {
                m.addSeparator();
                m.addSectionHeader ("Guida negli arrangiamenti");
                const bool original = engine.getSong().originalGuideInArrangements;
                m.addItem (201, "Della base", true, original);
                m.addItem (202, "Generata", engine.hasGuideKit(), ! original);
            }
            m.addSeparator();
            m.addItem (310, "Rinomina...");
            m.addItem (301, "Sposta a sinistra", i > 0 && ! engine.isPlaying());
            m.addItem (302, "Sposta a destra", i + 1 < engine.numStems() && ! engine.isPlaying());
            m.addItem (300, "Rimuovi traccia", ! engine.isPlaying());
            m.showMenuAsync (juce::PopupMenu::Options(), [this, i] (int r)
            {
                if (r >= 1 && r <= 5) { engine.setTrackRole (i, r - 1); refreshLabels(); }
                if (r == 201 || r == 202)
                {
                    engine.setOriginalGuideInArrangements (r == 201);
                    if (onGuideChoiceChanged) onGuideChoiceChanged();
                }
                if (r == 300 && onRemoveTrack) onRemoveTrack (i);
                if (r == 310 && onRenameTrack) onRenameTrack (i);
                if ((r == 301 || r == 302) && onMoveTrack) onMoveTrack (i, r == 301 ? i - 1 : i + 1);
            });
        };

        strip->onGain = [this, i] (float db) { engine.setStemGainDb (i, db); };
        strip->onMute = [this, i] (bool m) { engine.setStemMute (i, m); };
        strip->onSolo = [this, i] (bool s) { engine.setStemSolo (i, s); };
        strip->onOutput = [this, i, nMono = monos.size()] (int index)
        {
            if (index < nMono)
                { engine.setStemMonoOutput (i, index); engine.songForEditing().manualOutputs = true; }
            else
            {
                engine.setStemMonoOutput (i, -1);
                engine.setStemOutputPair (i, index - nMono);
                engine.songForEditing().manualOutputs = true;
            }
        };
    }

    {
        MixerStrip::Config c;
        c.name = "Click";
        c.hasSolo = false;
        c.hasOutput = routing;
        c.lineBefore = true;
        c.outputs = monoNames (engine.getNumOutputChannels());
        c.outputIndex = juce::jmin (engine.getClickChannel(), c.outputs.size() - 1);
        c.accent = ui::col::warn;
        c.hasMoreButton = true;
        c.initialDb = clickDb;
        clickStrip = std::make_unique<MixerStrip> (c);
        clickStrip->setMuted (clickMuted);
        addAndMakeVisible (*clickStrip);
        clickStrip->onGain = [this] (float db) { clickDb = db; engine.setClickGainDb (db); engine.songForEditing().clickGainDb = db; };
        clickStrip->onMute = [this] (bool m) { clickMuted = m; engine.setClickEnabled (! m); engine.songForEditing().clickOn = m ? 0 : 1; };
        clickStrip->onOutput = [this] (int ch) { engine.setClickChannel (ch); if (onClickChannel) onClickChannel (ch); };
        clickStrip->onMore = [this] (juce::Component& b) { if (onClickOptions) onClickOptions (b); };
    }
    // loop lanes (shaker, tambourine...): like stems, mono or stereo outputs
    for (int i = 0; i < engine.numLoopLanes(); ++i)
    {
        const auto& lane = engine.getSong().loopLanes[(size_t) i];
        MixerStrip::Config c;
        c.name = engine.loopLaneName (i);
        c.sub = "Loop";
        c.hasSolo = false;
        c.hasOutput = routing;
        const int numOut = engine.getNumOutputChannels();
        const auto monos = monoNames (numOut);
        c.outputs = monos;
        c.outputs.addArray (pairNames (numOut));
        c.outputIndex = lane.monoOutput >= 0 ? juce::jmin (lane.monoOutput, monos.size() - 1)
                                             : juce::jmin (monos.size() + lane.outputPair, c.outputs.size() - 1);
        c.initialDb = lane.gainDb;
        c.accent = juce::Colour (0xffe0a96d);
        auto* strip = loopStrips.add (new MixerStrip (c));
        container.addAndMakeVisible (strip);
        strip->setMuted (engine.isLoopMuted (i));
        strip->onGain = [this, i] (float db) { engine.setLoopGainDb (i, db); };
        strip->onMute = [this, i] (bool m) { engine.setLoopMuted (i, m); };
        strip->onOutput = [this, i, nMono = monos.size()] (int index)
        {
            if (index < nMono) engine.setLoopOutput (i, index, 0);
            else engine.setLoopOutput (i, -1, index - nMono);
        };
    }

    if (engine.generatedGuideActive())
    {
        MixerStrip::Config c;
        c.name = "Guida";
        c.hasSolo = false;
        c.hasOutput = routing;
        c.outputs = monoNames (engine.getNumOutputChannels());
        c.outputIndex = juce::jmin (engine.getGuideChannel(), c.outputs.size() - 1);
        c.accent = juce::Colour (0xff4fc3f7);
        c.initialDb = guideDb;
        guideStrip = std::make_unique<MixerStrip> (c);
        guideStrip->setMuted (guideMuted);
        addAndMakeVisible (*guideStrip);
        guideStrip->onGain = [this] (float db) { guideDb = db; engine.setGuideGainDb (db); engine.songForEditing().guideGainDb = db; };
        guideStrip->onMute = [this] (bool m) { guideMuted = m; engine.setGuideMuted (m); engine.songForEditing().guideMuted = m; };
        guideStrip->onOutput = [this] (int ch) { engine.setGuideChannel (ch); if (onGuideChannel) onGuideChannel (ch); };
    }
    {
        MixerStrip::Config c;
        c.name = "Pad";
        c.hasSolo = false;
        c.hasOutput = routing;
        c.outputs = pairNames (engine.getNumOutputChannels());
        c.outputIndex = juce::jmin (engine.getPadOutputPair(), c.outputs.size() - 1);
        c.accent = juce::Colour (0xff8fb8ff);
        c.initialDb = padDb;
        padStrip = std::make_unique<MixerStrip> (c);
        padStrip->setMuted (padMuted);
        addAndMakeVisible (*padStrip);
        engine.setPadGainDb (padMuted ? -100.0f : padDb);
        padStrip->onGain = [this] (float db) { padDb = db; engine.songForEditing().padGainDb = db; if (! padMuted) engine.setPadGainDb (db); };
        padStrip->onMute = [this] (bool m) { padMuted = m; engine.songForEditing().padMuted = m; engine.setPadGainDb (m ? -100.0f : padDb); };
        padStrip->onOutput = [this] (int pair) { engine.setPadOutputPair (pair); if (onPadOutput) onPadOutput (pair); };
    }
    {
        MixerStrip::Config c;
        c.name = "Master";
        c.hasSolo = c.hasOutput = false;
        c.outputRow = routing;
        c.master = true;
        c.initialDb = masterDb; // kept from song to song
        masterStrip = std::make_unique<MixerStrip> (c);
        addAndMakeVisible (*masterStrip);
        engine.setMasterGainDb (masterMuted ? -100.0f : masterDb);
        masterStrip->setMuted (masterMuted);
        masterStrip->onGain = [this] (float db) { masterDb = db; if (! masterMuted) engine.setMasterGainDb (db); if (onMasterLevel) onMasterLevel (db); };
        masterStrip->onMute = [this] (bool m) { masterMuted = m; engine.setMasterGainDb (m ? -100.0f : masterDb); };
    }

    refreshLabels();
    resized();
}

int MixerComponent::dropIndexFor (int x) const
{
    return juce::jlimit (0, stemStrips.size(), (int) std::lround ((double) x / pitch()));
}

void MixerComponent::resized()
{
    auto r = getLocalBounds();
    if (ui::board())
    {
        // the app's own strips on the right, 100 px each; the tracks share the rest: 96 px, down to 72 before scrolling
        const int n = stemStrips.size() + loopStrips.size();
        int fixedN = 0;
        for (auto* s : { clickStrip.get(), guideStrip.get(), padStrip.get(), masterStrip.get() }) fixedN += s != nullptr;
        const int each = r.getWidth() < 900 ? 84 : 100;
        const int room = r.getWidth() - fixedN * each - 10;
        pitchNow = juce::jlimit (72, MixerStrip::stripWidth, n > 0 ? room / n : 96);
        const bool scroll = n * pitchNow > room;
        const int bar = scroll ? viewport.getScrollBarThickness() : 0;
        auto own = r;
        for (auto* s : { masterStrip.get(), padStrip.get(), guideStrip.get(), clickStrip.get() })
            if (s != nullptr) s->setBounds (own.removeFromRight (each).withTrimmedBottom (bar));
        viewport.setBounds (r.withWidth (room));
        viewport.setScrollBarsShown (false, scroll);
        container.setSize (juce::jmax (room, n * pitchNow), r.getHeight() - bar);
        for (int i = 0; i < stemStrips.size(); ++i) stemStrips[i]->setBounds (i * pitchNow, 0, pitchNow, container.getHeight());
        for (int i = 0; i < loopStrips.size(); ++i) loopStrips[i]->setBounds ((stemStrips.size() + i) * pitchNow, 0, pitchNow, container.getHeight());
        return;
    }
    pitchNow = 0;
    const int w = MixerStrip::stripWidth;

    // the tracks scroll if they don't fit: every strip leaves the same room at the bottom, so all rows line up
    const int fixed = (masterStrip != nullptr) + (padStrip != nullptr) + (guideStrip != nullptr) + (clickStrip != nullptr);
    const bool scrolls = (stemStrips.size() + loopStrips.size()) * w > r.getWidth() - fixed * w;
    auto own = r.withTrimmedBottom (scrolls ? viewport.getScrollBarThickness() : 0);
    if (masterStrip != nullptr)
        masterStrip->setBounds (own.removeFromRight (w));
    if (padStrip != nullptr)
        padStrip->setBounds (own.removeFromRight (w));
    if (guideStrip != nullptr)
        guideStrip->setBounds (own.removeFromRight (w));
    if (clickStrip != nullptr)
        clickStrip->setBounds (own.removeFromRight (w));
    r.setRight (own.getRight());

    const int n = stemStrips.size() + loopStrips.size();
    const int contentW = juce::jmax (r.getWidth(), n * w);
    const bool scroll = scrolls;
    const int viewH = r.getHeight();

    viewport.setBounds (r);
    viewport.setScrollBarsShown (false, scroll);
    container.setSize (contentW, viewH - (scroll ? viewport.getScrollBarThickness() : 0));
    for (int i = 0; i < stemStrips.size(); ++i)
        stemStrips[i]->setBounds (i * w, 0, w, container.getHeight());
    for (int i = 0; i < loopStrips.size(); ++i)
        loopStrips[i]->setBounds ((stemStrips.size() + i) * w, 0, w, container.getHeight());
}

void MixerComponent::refreshLabels()
{
    for (int i = 0; i < stemStrips.size(); ++i)
    {
        const auto role = (pbc::TrackRole) engine.stemRole (i);
        // only what needs saying: a file that is not there, a click or a guide and how much it is levelled
        juce::String text = " ";
        juce::Colour colour = ui::col::textDim;
        if (engine.isStemMissing (i))
        {
            text = "File mancante";
            colour = ui::col::hot;
        }
        else if (pbc::roleIsLevelled (role))
        {
            text = juce::String (pbc::trackRoleName (role));
            if (engine.levellerEnabled() && ! engine.stemLevellerPending (i) && std::abs (engine.stemLevellerDb (i)) >= 0.05f)
                text << "  " << ui::dbText (engine.stemLevellerDb (i));
        }
        stemStrips[i]->setSub (text, colour);
    }
}

bool MixerComponent::tick()
{
    if (engine.getNumOutputChannels() != shownOutputs) // another card: other outputs to choose from
    {
        shownOutputs = engine.getNumOutputChannels();
        rebuild();
    }
    bool drawn = false;
    for (int i = 0; i < stemStrips.size(); ++i)
        drawn |= stemStrips[i]->setMeter (engine.takeStemPeak (i));
    for (int i = 0; i < loopStrips.size(); ++i)
        drawn |= loopStrips[i]->setMeter (engine.takeLoopPeak (i));
    if (clickStrip != nullptr) drawn |= clickStrip->setMeter (engine.takeClickPeak());
    if (guideStrip != nullptr) drawn |= guideStrip->setMeter (engine.takeGuidePeak());
    if (padStrip != nullptr)   drawn |= padStrip->setMeter (engine.takePadPeak());
    if (masterStrip != nullptr) drawn |= masterStrip->setMeter (engine.takeMasterPeak());
    return drawn;
}

bool MixerComponent::moving() const
{
    for (auto* s : stemStrips) if (s->moving()) return true;
    for (auto* s : loopStrips) if (s->moving()) return true;
    for (auto* s : { clickStrip.get(), guideStrip.get(), padStrip.get(), masterStrip.get() })
        if (s != nullptr && s->moving()) return true;
    return false;
}
