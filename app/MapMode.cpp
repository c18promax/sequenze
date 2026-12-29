#include "MapMode.h"
#include "MainComponent.h"
#include "SettingsView.h"

namespace
{
juce::Colour modeColour (bool midi) { return juce::Colour (midi ? 0xff5b93f5 : 0xffff8126); }
juce::String rangeText (const juce::String& target, float pos)
{
    if (target == "pad.cutoff") return juce::String (juce::roundToInt (200.0 * std::pow (100.0, (double) pos))) + " Hz";
    const float db = ui::Fader::posToDb (pos);
    return db <= -59.5f ? juce::String ("-inf") : juce::String (db, 1).replaceCharacter ('.', ',');
}
}

// ---------------------------------------------------------------------------------------------
// What can be given
// ---------------------------------------------------------------------------------------------
std::vector<MainComponent::MapTarget> MainComponent::mapTargets()
{
    std::vector<MapTarget> out;
    auto add = [&] (const juce::String& id, const juce::String& name, juce::Component& c, juce::Rectangle<int> within, bool fader)
    {
        if (! c.isShowing()) return;
        const auto r = getLocalArea (&c, c.getLocalBounds()).getIntersection (within);
        if (r.getWidth() >= 8 && r.getHeight() >= 8) out.push_back ({ id, name, r, fader });
    };
    const auto all = getLocalBounds();
    const bool midi = mapMode == MapMode::Midi;
    for (const auto& [id, name, b] : { std::tuple<const char*, const char*, ui::IconButton*> { "clickfirst", "Prima solo il click", &clickFirstButton },
                                       { "rewind", "Torna all'inizio", &rewindButton }, { "play", "Play / pausa", &playButton }, { "fade", "Sfuma", &fadeButton },
                                       { "pad", "Pad", &padButton }, { "edit", "Edit", &editButton }, { "timeline", "Timeline", &timelineButton },
                                       { "follow", "Segui", &followButton }, { "zoomout", "Zoom -", &zoomOutButton }, { "zoomin", "Zoom +", &zoomInButton }, { "fit", "Adatta", &fitButton } })
        add (id, name, *b, all, false);
    const auto bar = getLocalArea (&sectionBar, sectionBar.blocksArea());
    if (sectionBar.isShowing())
        for (int i = 0; i < (int) engine.playBlocks().size(); ++i)
        {
            const auto r = getLocalArea (&sectionBar, sectionBar.blockBounds (i)).getIntersection (bar);
            if (r.getWidth() >= 12) out.push_back ({ "block." + juce::String (i + 1), "Parte " + juce::String (i + 1), r, false });
        }
    for (const auto& s : mixer.strips())
    {
        const auto within = getLocalArea (&mixer, s.within);
        if (midi) add (s.id + ".gain", s.name + "  volume", s.strip->faderPart(), within, true);
        if (s.strip->hasMute()) add (s.id + ".mute", s.name + "  mute", s.strip->mutePart(), within, false);
        if (s.strip->hasSolo()) add (s.id + ".solo", s.name + "  solo", s.strip->soloPart(), within, false);
    }
    if (mapPanel != nullptr)
        for (int i = 0; i < MapPanel::extras; ++i)
        {
            const bool fader = juce::String (MapPanel::extraId (i)) == "pad.cutoff";
            if (! fader || midi) out.push_back ({ MapPanel::extraId (i), MapPanel::extraName (i), getLocalArea (mapPanel.get(), mapPanel->extraArea (i)), fader });
        }
    return out;
}

juce::String MainComponent::mapName (const juce::String& id)
{
    for (const auto& t : mapTargets()) if (t.id == id) return t.name;
    for (const auto& s : mixer.strips()) // there, but scrolled away
        if (id.startsWith (s.id + ".") && s.id != "pad") return s.name + (id.endsWith (".gain") ? "  volume" : id.endsWith (".mute") ? "  mute" : "  solo");
    static const std::map<juce::String, juce::String> fixed { { "clickfirst", "Prima solo il click" }, { "follow", "Segui" }, { "zoomout", "Zoom -" }, { "zoomin", "Zoom +" }, { "fit", "Adatta" },
                                                              { "pad.gain", "Pad  volume" }, { "pad.mute", "Pad  mute" }, { "guide.gain", "Guida  volume" }, { "guide.mute", "Guida  mute" } };
    if (const auto it = fixed.find (id); it != fixed.end()) return it->second;
    const auto what = id.fromFirstOccurrenceOf (".", false, false);
    if (id.startsWith ("block.")) return "Parte " + what;
    const juce::String kind = what == "gain" ? "  volume" : "  " + what;
    if (id.startsWithChar ('t')) return "Traccia " + id.substring (1).upToFirstOccurrenceOf (".", false, false) + kind;
    if (id.startsWithChar ('l')) return "Loop " + id.substring (1).upToFirstOccurrenceOf (".", false, false) + kind;
    return id;
}

// ---------------------------------------------------------------------------------------------
// On, off, learning
// ---------------------------------------------------------------------------------------------
void MainComponent::setMapMode (MapMode m)
{
    if (m != MapMode::Off && welcome != nullptr) return;
    if (m == mapMode) m = MapMode::Off; // the same button again
    mapMode = m;
    mapSelected.clear();
    const bool on = m != MapMode::Off;
    if (m == MapMode::Midi && settings.surfaceId.isEmpty()) // only one is there: that one
        if (const auto d = juce::MidiInput::getAvailableDevices(); d.size() == 1) chooseSurface (d[0].identifier, d[0].name);
    keyMapButton.setOn (m == MapMode::Key);
    midiMapButton.setOn (m == MapMode::Midi);
    mapOverlay.reset();
    mapPanel.reset();
    setlistPanel.setVisible (! on);
    if (on)
    {
        mapPanel = std::make_unique<MapPanel> (*this);
        addAndMakeVisible (*mapPanel);
        mapPanel->setBounds (setlistPanel.getBounds());
        mapOverlay = std::make_unique<MapOverlay> (*this);
        addAndMakeVisible (*mapOverlay);
        mapOverlay->setBounds (getLocalBounds());
        grabKeyboardFocus();
    }
    refreshMapMode();
    wake();
    repaint();
}

void MainComponent::refreshMapMode()
{
    if (mapMode != MapMode::Off && welcome != nullptr) { setMapMode (MapMode::Off); return; }
    if (mapPanel != nullptr) { if (mapPanel->getBounds() != setlistPanel.getBounds()) mapPanel->setBounds (setlistPanel.getBounds()); mapPanel->refresh(); }
    if (mapOverlay != nullptr) { if (mapOverlay->getBounds() != getLocalBounds()) mapOverlay->setBounds (getLocalBounds()); if (getChildComponent (getNumChildComponents() - 1) != mapOverlay.get()) mapOverlay->toFront (false); mapOverlay->refresh(); }
}

void MainComponent::pickTarget (const juce::String& id)
{
    mapSelected = id;
    refreshMapMode();
}

void MainComponent::chooseSurface (const juce::String& id, const juce::String& name)
{
    settings.surfaceId = id;
    settings.surfaceName = name;
    surface.choose (id, name);
    saveAppSettings();
    refreshMapMode();
}

bool MainComponent::mapKey (const juce::KeyPress& k)
{
    const int code = ControlMap::keyCode (k);
    if (mapMode != MapMode::Off)
    {
        if (k == juce::KeyPress::escapeKey) { setMapMode (MapMode::Off); return true; }
        if (k.getKeyCode() == juce::KeyPress::deleteKey || k.getKeyCode() == juce::KeyPress::backspaceKey)
        {
            controls.remove (mapSelected, mapMode == MapMode::Midi);
            saveAppSettings();
            refreshMapMode();
            return true;
        }
        if (code == 0) return false; // Space plays, Cmd+Z undoes...
        if (mapMode == MapMode::Key && mapSelected.isNotEmpty())
        {
            Mapping m;
            m.target = mapSelected;
            m.key = code;
            controls.assign (m);
            saveAppSettings();
            refreshMapMode();
        }
        return true;
    }
    if (code == 0) return false;
    juce::StringArray targets; // (what one of them does can change the list)
    for (const auto& m : controls.all) if (! m.midi && m.key == code) targets.add (m.target);
    if (targets.isEmpty()) return false;
    if (heldKey == code) return true; // it repeats while it is held
    heldKey = juce::KeyPress::isKeyCurrentlyDown (code) ? code : 0;
    for (const auto& t : targets) pressTarget (t);
    return true;
}

void MainComponent::mapMidi (const juce::MidiMessage& msg)
{
    const auto from = ControlMap::fromMidi (msg);
    if (! from) return;
    if (mapMode == MapMode::Key) return;
    if (mapMode == MapMode::Midi)
    {
        if (mapSelected.isEmpty()) return;
        const bool fader = isFaderTarget (mapSelected);
        if (fader && ! from->cc) return; // a note has no travel
        if (const auto* old = controls.find (mapSelected, true); old != nullptr && old->sameControl (*from)) return;
        auto m = *from;
        m.target = mapSelected;
        controls.assign (m);
        saveAppSettings();
        refreshMapMode();
        return;
    }
    juce::StringArray presses;
    std::vector<std::pair<juce::String, float>> moves;
    for (auto& m : controls.all)
    {
        if (! m.midi || ! m.sameControl (*from)) continue;
        if (isFaderTarget (m.target))
        {
            const float now = faderTarget (m.target);
            if (now < 0.0f) { m.setTo = m.lastPos = -1.0f; continue; } // not in this song
            if (const auto to = ControlMap::fader (m, msg.getControllerValue(), now, settings.pickUp)) moves.push_back ({ m.target, *to });
        }
        else if (ControlMap::isPress (m, msg, juce::Time::getMillisecondCounter())) presses.add (m.target);
    }
    for (const auto& [t, v] : moves) moveTarget (t, v);
    for (const auto& t : presses) pressTarget (t);
}

// ---------------------------------------------------------------------------------------------
// Doing it
// ---------------------------------------------------------------------------------------------
bool MainComponent::isFaderTarget (const juce::String& id) { return id.endsWith (".gain") || id == "pad.cutoff"; }

float MainComponent::faderTarget (const juce::String& id)
{
    if (id == "pad.cutoff") return (float) juce::jlimit (0.0, 1.0, std::log (juce::jmax (200.0, (double) engine.getSong().padCutoffHz) / 200.0) / std::log (100.0));
    for (const auto& s : mixer.strips()) if (id == s.id + ".gain") return ui::Fader::dbToPos (s.strip->getDb());
    return -1.0f;
}

void MainComponent::moveTarget (const juce::String& id, float pos)
{
    wake();
    if (id == "pad.cutoff") { setSongPadCutoff ((float) (200.0 * std::pow (100.0, (double) pos)), false); return; } // (saved with the song, once a second)
    for (const auto& s : mixer.strips()) if (id == s.id + ".gain") { s.strip->moveTo (ui::Fader::posToDb (pos)); return; }
}

void MainComponent::pressTarget (const juce::String& id)
{
    if (welcome != nullptr) { if (id == "pad") padButton.click(); return; }
    wake();
    const int blocks = (int) engine.playBlocks().size();
    auto toBlock = [&] (int k)
    {
        if (k < 0 || k >= blocks) return;
        if (engine.isPlaying()) engine.requestBlockJump (k); else engine.locateBlock (k);
    };
    const int from = engine.pendingJumpBlock() >= 0 ? engine.pendingJumpBlock() : engine.currentBlock();
    if (id == "play") togglePlay();
    else if (id == "song.next") queueRelative (+1);
    else if (id == "song.previous") queueRelative (-1);
    else if (id == "part.next") toBlock (from + 1);
    else if (id == "part.previous") toBlock (from - 1);
    else if (id == "part.loop") engine.toggleBlockLoop (engine.currentBlock());
    else if (id.startsWith ("block.")) toBlock (id.fromFirstOccurrenceOf (".", false, false).getIntValue() - 1);
    else
    {
        for (const auto& [name, b] : { std::pair<const char*, ui::IconButton*> { "clickfirst", &clickFirstButton }, { "rewind", &rewindButton }, { "fade", &fadeButton }, { "pad", &padButton },
                                       { "edit", &editButton }, { "timeline", &timelineButton }, { "follow", &followButton }, { "zoomout", &zoomOutButton }, { "zoomin", &zoomInButton }, { "fit", &fitButton } })
            if (id == name) { b->click(); return; }
        for (const auto& s : mixer.strips())
        {
            if (id == s.id + ".mute" && s.strip->hasMute()) { s.strip->mutePart().click(); return; }
            if (id == s.id + ".solo" && s.strip->hasSolo()) { s.strip->soloPart().click(); return; }
        }
    }
}

// ---------------------------------------------------------------------------------------------
// The light over the commands
// ---------------------------------------------------------------------------------------------
void MapOverlay::refresh()
{
    juce::String now;
    const bool midi = owner.mapMode == MainComponent::MapMode::Midi;
    for (const auto& t : owner.mapTargets())
    {
        const auto* m = owner.controls.find (t.id, midi);
        now << t.id << t.area.toString() << (m != nullptr ? m->label() + juce::String (m->channel) : juce::String()) << ";";
    }
    now << owner.mapSelected;
    if (now != shown) { shown = now; repaint(); }
}

juce::String MapOverlay::at (juce::Point<int> p) const
{
    juce::String id;
    int size = std::numeric_limits<int>::max();
    for (const auto& t : owner.mapTargets())
        if (const int s = t.area.getWidth() * t.area.getHeight(); t.area.contains (p) && s < size) { id = t.id; size = s; }
    return id;
}

bool MapOverlay::hitTest (int x, int y) { return at ({ x, y }).isNotEmpty(); }

void MapOverlay::mouseDown (const juce::MouseEvent& e)
{
    owner.grabKeyboardFocus();
    owner.pickTarget (at (e.getPosition()));
}

void MapOverlay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const auto p = e.getPosition();
    if (owner.mixer.getBounds().contains (p)) owner.mixer.mouseWheelMove (e.getEventRelativeTo (&owner.mixer), w);
    else if (owner.sectionBar.getBounds().contains (p)) owner.sectionBar.mouseWheelMove (e.getEventRelativeTo (&owner.sectionBar), w);
}

void MapOverlay::paint (juce::Graphics& g)
{
    const bool midi = owner.mapMode == MainComponent::MapMode::Midi;
    const auto colour = modeColour (midi);
    const auto targets = owner.mapTargets();
    for (const auto& t : targets)
    {
        const auto r = t.area.toFloat();
        const bool round = std::abs (r.getWidth() - r.getHeight()) < 3.0f;
        const float c = round && ui::board() ? r.getWidth() * 0.5f : juce::jmin (10.0f, r.getHeight() * 0.4f);
        const bool picked = t.id == owner.mapSelected;
        const auto* m = owner.controls.find (t.id, midi);
        g.setColour (colour.withAlpha (picked ? 0.75f : 0.42f));
        g.fillRoundedRectangle (r, c);
        if (picked)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (r.reduced (1.0f), juce::jmax (1.0f, c - 1.0f), 2.0f);
        }
        if (m == nullptr) continue;
        // its key or control, on a small plate
        const auto text = m->label();
        const auto f = ui::font (r.getWidth() < 34.0f ? 9.0f : 12.0f, true);
        const float w = juce::jmin (juce::jmax (r.getWidth(), 28.0f), juce::GlyphArrangement::getStringWidth (f, text) + 10.0f), h = f.getHeight() + 4.0f;
        const auto plate = juce::Rectangle<float> (w, h).withCentre ({ r.getWidth() > 90.0f ? r.getRight() - w * 0.5f - 8.0f : r.getCentreX(), r.getCentreY() }); // (wide ones: clear of the name)
        g.setColour (juce::Colour (0xff101010));
        g.fillRoundedRectangle (plate, 4.0f);
        g.setColour (colour.brighter (0.3f));
        g.setFont (f);
        g.drawFittedText (text, plate.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    }
}

// ---------------------------------------------------------------------------------------------
// The list
// ---------------------------------------------------------------------------------------------
const char* MapPanel::extraId (int i) { static const char* const ids[] = { "song.previous", "song.next", "part.previous", "part.next", "part.loop", "pad.cutoff" }; return ids[i]; }
const char* MapPanel::extraName (int i) { static const char* const names[] = { "Canzone prima", "Canzone dopo", "Parte prima", "Parte dopo", "Ripeti parte", "Cutoff pad" }; return names[i]; }

MapPanel::MapPanel (MainComponent& o) : owner (o)
{
    surface.setFontSize (ui::board() ? 13.0f : 12.0f);
    surface.onClick = [this] { showSettingsWindow (owner, SettingsPage::Control); };
    addChildComponent (surface);
}

juce::Rectangle<int> MapPanel::extraArea (int i) const
{
    const int w = (getWidth() - 40 - 8) / 2;
    return { 20 + (i % 2) * (w + 8), 58 + (i / 2) * 38, w, 32 };
}

juce::Rectangle<int> MapPanel::listArea() const { return getLocalBounds().withTrimmedTop (58 + 3 * 38 + 10).withTrimmedBottom (surface.isVisible() ? 92 : 44); }
juce::Rectangle<int> MapPanel::row (int i) const { const auto a = listArea(); return { a.getX() + 12, a.getY() + i * rowH - (int) scroll, a.getWidth() - 24, rowH }; }

std::vector<int> MapPanel::rows() const
{
    std::vector<int> r;
    const bool midi = owner.mapMode == MainComponent::MapMode::Midi;
    for (size_t i = 0; i < owner.controls.all.size(); ++i) if (owner.controls.all[i].midi == midi) r.push_back ((int) i);
    return r;
}

void MapPanel::resized() { surface.setBounds (16, getHeight() - 60, getWidth() - 32, 44); }

void MapPanel::refresh()
{
    const bool midi = owner.mapMode == MainComponent::MapMode::Midi;
    if (surface.isVisible() != midi) surface.setVisible (midi);
    const auto& st = owner.settings;
    surface.setText (st.surfaceId.isEmpty() ? juce::String ("Scegli la superficie...") : st.surfaceName + (owner.surface.connected() ? "" : "  (scollegata)"));
    juce::String now = owner.mapSelected;
    for (int i : rows()) { const auto& m = owner.controls.all[(size_t) i]; now << m.target << m.label() << m.channel << owner.mapName (m.target); }
    if (now != shown) { shown = now; repaint(); }
}

void MapPanel::paint (juce::Graphics& g)
{
    const bool midi = owner.mapMode == MainComponent::MapMode::Midi;
    if (! ui::board()) g.fillAll (ui::col::panel);
    g.setColour (modeColour (midi));
    g.setFont (ui::font (15.0f, true));
    g.drawText (midi ? "Mappature MIDI" : "Mappature tasti", 24, 16, getWidth() - 48, 32, juce::Justification::centredLeft);
    for (int i = 0; i < extras; ++i)
    {
        const bool off = juce::String (extraId (i)) == "pad.cutoff" && ! midi; // a key has no travel
        if (off) continue;
        const auto r = extraArea (i).toFloat();
        g.setColour (ui::col::panelHi);
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (ui::col::text);
        g.setFont (ui::font (12.0f, true));
        // (the plate with the key is on the right: the name leaves it room)
        g.drawText (extraName (i), r.reduced (9.0f, 0.0f), owner.controls.find (extraId (i), midi) != nullptr ? juce::Justification::centredLeft : juce::Justification::centred, true);
    }

    const auto list = rows();
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (listArea());
        for (int k = 0; k < (int) list.size(); ++k)
        {
            const auto& m = owner.controls.all[(size_t) list[(size_t) k]];
            const auto r = row (k);
            if (m.target == owner.mapSelected)
            {
                g.setColour (modeColour (midi).withAlpha (0.25f));
                g.fillRoundedRectangle (r.reduced (0, 2).toFloat(), 10.0f);
            }
            auto in = r.reduced (10, 5);
            const auto x = in.removeFromRight (18).toFloat().withSizeKeepingCentre (8.0f, 8.0f);
            g.setColour (ui::col::textDim);
            g.drawLine ({ x.getTopLeft(), x.getBottomRight() }, 1.8f);
            g.drawLine ({ x.getTopRight(), x.getBottomLeft() }, 1.8f);
            in.removeFromRight (6);
            g.setColour (ui::col::text);
            g.setFont (ui::font (13.5f, true));
            g.drawText (owner.mapName (m.target), in.removeFromTop (19), juce::Justification::centredLeft, true);
            g.setFont (ui::font (12.0f));
            g.setColour (modeColour (midi).brighter (0.3f));
            g.drawText (midi ? m.label() + "   Ch " + juce::String (m.channel) : m.label(), in, juce::Justification::centredLeft, true);
            if (MainComponent::isFaderTarget (m.target)) // from ... to: dragged up and down
            {
                g.setColour (ui::col::textDim);
                g.drawText (rangeText (m.target, m.lo), in.removeFromRight (112).removeFromLeft (54), juce::Justification::centredRight, false);
                g.drawText (rangeText (m.target, m.hi), r.reduced (10, 5).withTrimmedRight (24).removeFromRight (54).withTrimmedTop (19), juce::Justification::centredRight, false);
            }
        }
    }
    const auto& pick = owner.mapSelected;
    juce::String help;
    if (pick.isEmpty()) help = "Clicca un comando acceso";
    else if (owner.controls.find (pick, midi) != nullptr) help = "Canc per togliere";
    else help = ! midi ? "Premi un tasto" : MainComponent::isFaderTarget (pick) ? "Muovi un fader o una manopola" : "Premi un tasto o un pedale MIDI";
    g.setColour (pick.isEmpty() ? ui::col::textDim : ui::col::text);
    g.setFont (ui::font (13.0f, true));
    g.drawText (help, 20, listArea().getBottom() + 4, getWidth() - 40, 24, juce::Justification::centredLeft, true);
}

void MapPanel::mouseDown (const juce::MouseEvent& e)
{
    dragRow = -1;
    if (! listArea().contains (e.getPosition())) return;
    const auto list = rows();
    for (int k = 0; k < (int) list.size(); ++k)
    {
        const auto r = row (k);
        if (! r.contains (e.getPosition())) continue;
        const auto m = owner.controls.all[(size_t) list[(size_t) k]];
        if (e.x > r.getRight() - 32)
        {
            owner.controls.remove (m.target, m.midi);
            owner.saveAppSettings();
            owner.refreshMapMode();
            return;
        }
        owner.pickTarget (m.target);
        if (MainComponent::isFaderTarget (m.target) && e.y > r.getY() + 20 && e.x > r.getRight() - 154)
        {
            dragRow = list[(size_t) k];
            dragHi = e.x > r.getRight() - 92;
            dragFrom = dragHi ? m.hi : m.lo;
        }
        return;
    }
}

void MapPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (dragRow < 0 || (size_t) dragRow >= owner.controls.all.size()) return;
    auto& m = owner.controls.all[(size_t) dragRow];
    (dragHi ? m.hi : m.lo) = juce::jlimit (0.0f, 1.0f, dragFrom - (float) e.getDistanceFromDragStartY() / 200.0f);
    m.setTo = -1.0f;
    repaint();
}

void MapPanel::mouseUp (const juce::MouseEvent&)
{
    if (dragRow >= 0) owner.saveAppSettings();
    dragRow = -1;
}

void MapPanel::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    const float most = juce::jmax (0.0f, (float) ((int) rows().size() * rowH - listArea().getHeight()));
    scroll = juce::jlimit (0.0f, most, scroll - w.deltaY * 200.0f);
    repaint();
}
