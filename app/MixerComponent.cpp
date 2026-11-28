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
    for (int i = 0; i < cfg.choices.size(); ++i)
    {
        auto* b = choiceButtons.add (new ui::IconButton (ui::IconButton::Icon::None, cfg.choices[i]));
        b->setFontSize (10.0f);
        b->setToggleable (true);
        b->setOnColour (cfg.accent);
        b->setOn (i == cfg.choiceIndex);
        b->onClick = [this, i] { setChoice (i); if (onChoice) onChoice (i); };
        addAndMakeVisible (b);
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
        outputBox.setColour (juce::ComboBox::backgroundColourId, ui::col::panelHi);
        outputBox.setColour (juce::ComboBox::outlineColourId, ui::col::line);
        outputBox.setColour (juce::ComboBox::textColourId, ui::col::textDim);
        outputBox.setColour (juce::ComboBox::arrowColourId, ui::col::textFaint);
        outputBox.onChange = [this] { if (onOutput) onOutput (outputBox.getSelectedId() - 1); };
    }
}

void MixerStrip::paint (juce::Graphics& g)
{
    auto r = getLocalBounds();
    g.setColour (cfg.master ? ui::col::panelHi : ui::col::panel);
    g.fillRect (r);
    g.setColour (ui::col::line);
    g.fillRect (r.getRight() - 1, 0, 1, r.getHeight());

    g.setColour (ui::col::text);
    g.setFont (ui::mono (11.0f));
    g.drawText (dbString, 0, 6, getWidth(), 14, juce::Justification::centred, false);

    auto nameArea = juce::Rectangle<int> (3, getHeight() - (cfg.sub.isEmpty() ? 22 : 32), getWidth() - 6, 14);
    g.setColour (cfg.master ? ui::col::text : ui::col::text.withAlpha (0.92f));
    g.setFont (ui::font (11.5f, true));
    g.drawText (cfg.name, nameArea, juce::Justification::centred, true);
    if (cfg.sub.isNotEmpty())
    {
        g.setColour (subColour);
        g.setFont (ui::font (9.5f));
        g.drawText (cfg.sub, nameArea.translated (0, 13), juce::Justification::centred, true);
    }
}

void MixerStrip::mouseUp (const juce::MouseEvent& e)
{
    if (onNameClicked && e.getPosition().y > getHeight() - 36)
        onNameClicked();
}

void MixerStrip::setChoice (int index)
{
    cfg.choiceIndex = index;
    for (int i = 0; i < choiceButtons.size(); ++i)
        choiceButtons[i]->setOn (i == index);
}

void MixerStrip::resized()
{
    auto r = getLocalBounds().reduced (4, 0);
    r.removeFromTop (24);

    const int bottomNames = cfg.sub.isEmpty() ? 24 : 34;
    r.removeFromBottom (bottomNames);

    if (cfg.hasOutput)
    {
        outputBox.setBounds (r.removeFromBottom (22).reduced (2, 0));
        r.removeFromBottom (4);
    }
    if (! choiceButtons.isEmpty())
    {
        auto row = r.removeFromBottom (20);
        const int w = row.getWidth() / choiceButtons.size();
        for (auto* b : choiceButtons)
            b->setBounds (row.removeFromLeft (w).reduced (1, 0));
        r.removeFromBottom (4);
    }
    if (cfg.hasMute || cfg.hasSolo)
    {
        auto row = r.removeFromBottom (24);
        if (cfg.hasMute && cfg.hasSolo)
        {
            muteButton.setBounds (row.removeFromLeft (row.getWidth() / 2).reduced (2, 0));
            soloButton.setBounds (row.reduced (2, 0));
        }
        else if (cfg.hasMute)
        {
            muteButton.setBounds (row.reduced (10, 0));
        }
        r.removeFromBottom (4);
    }

    meter.setBounds (r.removeFromLeft (9).reduced (0, 4));
    r.removeFromLeft (2);
    fader.setBounds (r);
}

// ---------------------------------------------------------------------------------------------
// MixerComponent
// ---------------------------------------------------------------------------------------------

MixerComponent::MixerComponent (AudioEngine& e) : engine (e)
{
    viewport.setViewedComponent (&container, false);
    viewport.setScrollBarsShown (false, true);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);
    rebuild();
}

void MixerComponent::paint (juce::Graphics& g)
{
    g.fillAll (ui::col::panel);
    g.setColour (ui::col::line);
    g.fillRect (0, 0, getWidth(), 1);
}

void MixerComponent::rebuild()
{
    stemStrips.clear();
    loopStrips.clear();
    clickStrip.reset();
    guideStrip.reset();
    padStrip.reset();
    masterStrip.reset();
    clickDb = padDb = 0.0f;
    clickMuted = padMuted = false;

    for (int i = 0; i < engine.numStems(); ++i)
    {
        MixerStrip::Config c;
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
        strip->onNameClicked = [this, i]
        {
            juce::PopupMenu m;
            m.addSectionHeader ("Tipo di traccia");
            for (auto r : { pbc::TrackRole::Music, pbc::TrackRole::Vocals, pbc::TrackRole::Drums,
                            pbc::TrackRole::Click, pbc::TrackRole::Guide })
                m.addItem ((int) r + 1, pbc::trackRoleName (r), true, engine.stemRole (i) == (int) r);
            m.addSeparator();
            m.addItem (100, "Click e Guida: livellate in LUFS.  Batteria, Click, Guida: mai trasposte.", false, false);
            m.showMenuAsync (juce::PopupMenu::Options(), [this, i] (int r)
            {
                if (r >= 1 && r <= 5) { engine.setTrackRole (i, r - 1); refreshLabels(); }
            });
        };

        strip->onGain = [this, i] (float db) { engine.setStemGainDb (i, db); };
        strip->onMute = [this, i] (bool m) { engine.setStemMute (i, m); };
        strip->onSolo = [this, i] (bool s) { engine.setStemSolo (i, s); };
        strip->onOutput = [this, i, nMono = monos.size()] (int index)
        {
            if (index < nMono)
                engine.setStemMonoOutput (i, index);
            else
            {
                engine.setStemMonoOutput (i, -1);
                engine.setStemOutputPair (i, index - nMono);
            }
        };
    }

    {
        MixerStrip::Config c;
        c.name = "Click";
        c.sub = "mono";
        c.hasSolo = false;
        c.outputs = monoNames (engine.getNumOutputChannels());
        c.outputIndex = juce::jmin (engine.getClickChannel(), c.outputs.size() - 1);
        c.accent = ui::col::warn;
        c.choices = { "1/4", "1/8", "1/16" };
        c.choiceIndex = clickSubdivision;
        clickStrip = std::make_unique<MixerStrip> (c);
        clickStrip->setMuted (! engine.isClickEnabled());
        clickMuted = ! engine.isClickEnabled();
        addAndMakeVisible (*clickStrip);
        clickStrip->onGain = [this] (float db) { clickDb = db; engine.setClickGainDb (db); };
        clickStrip->onMute = [this] (bool m) { clickMuted = m; engine.setClickEnabled (! m); };
        clickStrip->onOutput = [this] (int ch) { engine.setClickChannel (ch); };
        clickStrip->onChoice = [this] (int i) { clickSubdivision = i; if (onClickSubdivision) onClickSubdivision (i); };
    }
    // loop lanes (shaker, tambourine...): like stems, mono or stereo outputs
    for (int i = 0; i < engine.numLoopLanes(); ++i)
    {
        const auto& lane = engine.getSong().loopLanes[(size_t) i];
        MixerStrip::Config c;
        c.name = engine.loopLaneName (i);
        c.sub = "LOOP";
        c.hasSolo = false;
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
        c.sub = "generata";
        c.hasSolo = false;
        c.outputs = monoNames (engine.getNumOutputChannels());
        c.outputIndex = juce::jmin (engine.getGuideChannel(), c.outputs.size() - 1);
        c.accent = juce::Colour (0xff4fc3f7);
        c.initialDb = guideDb;
        guideStrip = std::make_unique<MixerStrip> (c);
        guideStrip->setMuted (guideMuted);
        addAndMakeVisible (*guideStrip);
        guideStrip->onGain = [this] (float db) { guideDb = db; engine.setGuideGainDb (db); };
        guideStrip->onMute = [this] (bool m) { guideMuted = m; engine.setGuideMuted (m); };
        guideStrip->onOutput = [this] (int ch) { engine.setGuideChannel (ch); if (onGuideChannel) onGuideChannel (ch); };
    }
    {
        MixerStrip::Config c;
        c.name = "Pad";
        c.hasSolo = false;
        c.outputs = pairNames (engine.getNumOutputChannels());
        c.outputIndex = 0;
        c.accent = juce::Colour (0xff8fb8ff);
        c.initialDb = -3.0f;
        padStrip = std::make_unique<MixerStrip> (c);
        addAndMakeVisible (*padStrip);
        padDb = -3.0f;
        engine.setPadGainDb (padDb);
        padStrip->onGain = [this] (float db) { padDb = db; if (! padMuted) engine.setPadGainDb (db); };
        padStrip->onMute = [this] (bool m) { padMuted = m; engine.setPadGainDb (m ? -100.0f : padDb); };
        padStrip->onOutput = [this] (int pair) { engine.setPadOutputPair (pair); };
    }
    {
        MixerStrip::Config c;
        c.name = "Master";
        c.hasMute = c.hasSolo = c.hasOutput = false;
        c.master = true;
        masterStrip = std::make_unique<MixerStrip> (c);
        addAndMakeVisible (*masterStrip);
        engine.setMasterGainDb (0.0f);
        masterStrip->onGain = [this] (float db) { engine.setMasterGainDb (db); };
    }

    refreshLabels();
    resized();
}

void MixerComponent::resized()
{
    auto r = getLocalBounds().withTrimmedTop (1);
    const int w = MixerStrip::stripWidth;

    if (masterStrip != nullptr)
        masterStrip->setBounds (r.removeFromRight (w));
    if (padStrip != nullptr)
        padStrip->setBounds (r.removeFromRight (w));
    if (guideStrip != nullptr)
        guideStrip->setBounds (r.removeFromRight (w));
    if (clickStrip != nullptr)
        clickStrip->setBounds (r.removeFromRight (w));

    const int n = stemStrips.size() + loopStrips.size();
    const int contentW = juce::jmax (r.getWidth(), n * w);
    const bool scroll = contentW > r.getWidth();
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
        juce::String text = juce::String (pbc::trackRoleName (role)).toUpperCase();
        juce::Colour colour = ui::col::textDim;
        if (pbc::roleIsLevelled (role))
        {
            if (engine.stemLevellerPending (i))
                text << "  LUFS...";
            else if (engine.levellerEnabled())
            {
                text << "  " << (engine.stemLevellerDb (i) >= 0.0f ? "+" : "") << juce::String (engine.stemLevellerDb (i), 1);
                colour = ui::col::accent;
            }
        }
        stemStrips[i]->setSub (text, colour);
    }
}

void MixerComponent::tick()
{
    for (int i = 0; i < stemStrips.size(); ++i)
        stemStrips[i]->setMeter (engine.takeStemPeak (i));
    for (int i = 0; i < loopStrips.size(); ++i)
        loopStrips[i]->setMeter (engine.takeLoopPeak (i));
    if (clickStrip != nullptr) clickStrip->setMeter (engine.takeClickPeak());
    if (guideStrip != nullptr) guideStrip->setMeter (engine.takeGuidePeak());
    if (padStrip != nullptr)   padStrip->setMeter (engine.takePadPeak());
    if (masterStrip != nullptr) masterStrip->setMeter (engine.takeMasterPeak());
}
