#include "TimelineComponent.h"
#include "SectionBar.h"
#include "Parts.h"
#include "Ui.h"
#include <algorithm>
#include <cmath>

TimelineComponent::TimelineComponent (AudioEngine& e) : engine (e)
{
    setOpaque (true);
    addPartButton.setFontSize (11.0f);
    addPartButton.onClick = [this] { addPartAtPlayhead(); };
    addChildComponent (addPartButton);
    tapButton.setFontSize (11.0f);
    tapButton.setTooltip ("Mentre suona, batti l'uno di ogni battuta (tasto T)");
    tapButton.setActsOnPress (true);
    tapButton.onClick = [this] { if (onTap) onTap(); };
    addChildComponent (tapButton);
    addLoopButton.setFontSize (11.0f);
    addLoopButton.onClick = [this] { if (onAddLoops) onAddLoops(); };
    addChildComponent (addLoopButton);
}

bool TimelineComponent::deleteSelectedSection()
{
    auto& sg = engine.songForEditing();
    if (! editMode || selected < 0 || ! (sg.isEmpty() ? sg.deleteSectionRipple (selected) : sg.removeSection (selected)))
        return false;
    selected = -1;
    edited();
    return true;
}

void TimelineComponent::addPartAtPlayhead()
{
    if (! editMode)
        return;
    const int bar = (int) std::lround (song().tempo.secondsToBar (engine.positionSeconds()));
    showAddPartMenu (bar, &addPartButton);
}

void TimelineComponent::setStemPeaks (StemPeaks p)
{
    peaks = std::move (p);
    zoomToFit();
}

void TimelineComponent::updateStemPeaks (StemPeaks p) // some more are ready: the view stays
{
    peaks = std::move (p);
    repaint();
}

void TimelineComponent::songChanged()
{
    selected = -1;
    dragIndex = -1;
    lastAudible = 0xffffffffu;
    addPartButton.setVisible (editMode);
    tapButton.setVisible (editMode && ! song().isEmpty());
    updateLoopButton();
    zoomToFit();
}

void TimelineComponent::arrangementChanged()
{
    const bool was = arranged;
    refreshItems();
    if (was != arranged)
        zoomToFit(); // file order <-> arrangement order: a different length
    else
    {
        clampView();
        repaint();
    }
}

void TimelineComponent::setEditMode (bool on)
{
    editMode = on;
    hoverBoundary = -1;
    gridLocked = true;
    arrangementChanged(); // EDIT shows the file order
    addPartButton.setVisible (on);
    tapButton.setVisible (on && ! song().isEmpty());
    updateLoopButton();
    dragIndex = -1;
    setMouseCursor (juce::MouseCursor::NormalCursor);
    repaint();
}

// ---------------------------------------------------------------------------------------
// View
// ---------------------------------------------------------------------------------------

void TimelineComponent::refreshItems() const
{
    const auto& s = song();
    const auto& bl = engine.playBlocks();
    arranged = ! editMode && s.activeArrangement >= 0 && ! bl.empty();
    items.clear();
    if (arranged)
    {
        double at = s.sections[(size_t) bl.front().section].startBar;
        for (int k = 0; k < (int) bl.size(); ++k)
        {
            const auto& sec = s.sections[(size_t) bl[(size_t) k].section];
            items.push_back ({ bl[(size_t) k].section, k, at, sec.lengthBars });
            at += sec.lengthBars;
        }
    }
    else
        for (int i = 0; i < (int) s.sections.size(); ++i)
            items.push_back ({ i, -1, (double) s.sections[(size_t) i].startBar, s.sections[(size_t) i].lengthBars });
}

double TimelineComponent::viewToFileBar (double vb) const
{
    if (! arranged || items.empty())
        return vb;
    const auto& secs = song().sections;
    const Item* it = &items.back();
    if (vb < items.front().start)
        it = &items.front();
    else
        for (const auto& i : items)
            if (vb < i.start + i.bars) { it = &i; break; }
    return secs[(size_t) it->section].startBar + (vb - it->start);
}

double TimelineComponent::playViewBar() const
{
    const double fb = song().tempo.secondsToBar (engine.positionSecondsSmooth());
    if (! arranged || items.empty())
        return fb;
    const auto& it = items[(size_t) juce::jlimit (0, (int) items.size() - 1, engine.currentBlock())];
    return it.start + juce::jlimit (0.0, (double) it.bars, fb - song().sections[(size_t) it.section].startBar);
}

int TimelineComponent::currentItem() const
{
    return arranged ? engine.currentBlock() : engine.currentSectionIndex();
}

int TimelineComponent::pendingItem() const
{
    return arranged ? engine.pendingJumpBlock() : engine.pendingJumpSection();
}

int TimelineComponent::itemAtBar (double vb) const
{
    for (int i = 0; i < (int) items.size(); ++i)
        if (vb >= items[(size_t) i].start && vb < items[(size_t) i].start + items[(size_t) i].bars)
            return i;
    return -1;
}

double TimelineComponent::minBar() const
{
    refreshItems();
    if (arranged)
        return std::min (0.0, items.front().start);
    double m = std::min (0.0, song().tempo.secondsToBar (0.0));
    if (! song().sections.empty())
        m = std::min (m, (double) song().sections.front().startBar);
    return m;
}

double TimelineComponent::maxBar() const
{
    refreshItems();
    if (arranged)
        return std::max (32.0, items.back().start + items.back().bars + 1.0);
    double m = std::max (32.0, (double) song().totalBars() + 1.0);
    for (const auto& p : peaks)
        if (p != nullptr)
            m = std::max (m, song().tempo.secondsToBar (p->durationSeconds()));
    return m;
}

void TimelineComponent::clampView()
{
    if (folded && getWidth() > headerW + 40)
    {
        pxPerBar = juce::jlimit (0.2, 400.0, (double) (getWidth() - headerW - 24) / (maxBar() - minBar()));
        viewStartBar = minBar() - 0.3;
        return;
    }
    const double lo = minBar() - 0.5;
    const double hi = std::max (lo, maxBar() - visibleBars() + 1.0);
    viewStartBar = juce::jlimit (lo, hi, viewStartBar);
}

void TimelineComponent::zoomToFit()
{
    if (getWidth() <= headerW + 40)
        return;
    pxPerBar = juce::jlimit (folded ? 0.2 : 2.0, 400.0, (double) (getWidth() - headerW - 24) / (maxBar() - minBar()));
    viewStartBar = minBar() - 0.3;
    clampView();
    repaint();
}

void TimelineComponent::zoomBy (double factor, double anchorX)
{
    if (folded) return; // always the whole song
    if (anchorX < (double) headerW)
        anchorX = headerW + (getWidth() - headerW) * 0.5;
    const double anchorBar = xToBar (anchorX);
    pxPerBar = juce::jlimit (2.0, 600.0, pxPerBar * factor);
    viewStartBar = anchorBar - (anchorX - headerW) / pxPerBar;
    clampView();
    repaint();
}

void TimelineComponent::resized()
{
    const int bh = juce::jmax (24, sectionH - 8), by = rulerH + (sectionH - bh) / 2;
    addPartButton.setBounds (headerW - 62, by, 56, bh);
    tapButton.setBounds (ui::board() ? 0 : 8, by, ui::board() ? 42 : 44, bh);
    updateLoopButton();
    clampView();
}

bool TimelineComponent::addPartAtBar (int bar, int part)
{
    auto& s = engine.songForEditing();
    if (s.isEmpty() && (s.sections.empty() || bar < s.sections.front().startBar || bar >= s.sections.back().endBar()))
    {
        // empty song: the structure is built part by part (8 bars each, resize by dragging)
        auto add = [&s] (int start, int len, int p)
        {
            pbc::Section sc;
            sc.startBar = start;
            sc.lengthBars = len;
            s.sections.push_back (sc);
            pbc::setSectionPart (s, (int) s.sections.size() - 1, p);
        };
        if (s.sections.empty())
        {
            // a count-in bar before bar 1 (the guide counts it)
            s.tempo.setFirstBarSeconds (s.tempo.barToSeconds (1.0) - s.tempo.barToSeconds (0.0) + s.tempo.firstBarSeconds());
            add (-1, 1, pbc::CountIn);
            add (0, 8, part);
        }
        else
            add (s.sections.back().endBar(), 8, part);
        s.syncArrangements();
        if (s.activeArrangement >= 0) // the new part is also played at the end of the arrangement
            s.arrangements[(size_t) s.activeArrangement].blocks.push_back (s.sections.back().id);
        edited();
        return true;
    }
    if (s.sections.empty() || bar < s.sections.front().startBar || bar >= s.sections.back().endBar())
        return false;

    int idx = -1;
    for (size_t i = 0; i < s.sections.size(); ++i)
        if (s.sections[i].startBar == bar) idx = (int) i;
    if (idx < 0)
    {
        if (! s.splitSectionAtBar (bar))
            return false;
        for (size_t i = 0; i < s.sections.size(); ++i)
            if (s.sections[i].startBar == bar) idx = (int) i;
    }
    if (idx < 0)
        return false;
    pbc::setSectionPart (s, idx, part);
    edited();
    return true;
}

void TimelineComponent::showAddPartMenu (int bar, juce::Component* target)
{
    juce::PopupMenu m;
    m.addSectionHeader ("Nuova parte dalla battuta " + juce::String (bar + 1));
    for (int t = 0; t < pbc::partTypeCount(); ++t)
        m.addItem (100 + t, juce::String (pbc::partInfo (t).name));

    auto opts = juce::PopupMenu::Options();
    if (target != nullptr) opts = opts.withTargetComponent (target);
    juce::Component::SafePointer<TimelineComponent> safe (this);
    m.showMenuAsync (opts, [safe, bar] (int r)
    {
        if (safe != nullptr && r >= 100)
            safe->addPartAtBar (bar, r - 100);
    });
}

int TimelineComponent::numLanes() const
{
    return song().isEmpty() ? engine.numLoopLanes() : engine.numStems();
}

void TimelineComponent::updateLoopButton()
{
    const bool show = editMode && song().isEmpty() && engine.numLoopLanes() < pbc::maxLoopLanes;
    addLoopButton.setVisible (show);
    if (show)
    {
        const int laneH = juce::jmax (0, laneHeight());
        const int y = juce::jmin (getHeight() - 34, lanesTop() + laneH * engine.numLoopLanes() + 8);
        if (getHeight() < lanesTop() + 42) // folded: no room below, so next to "+ Parte" (an empty song has no Tap there)
            addLoopButton.setBounds (ui::board() ? -2 : 4, rulerH + (sectionH - juce::jmax (24, sectionH - 8)) / 2, ui::board() ? 46 : 50, juce::jmax (24, sectionH - 8));
        else
            addLoopButton.setBounds (ui::board() ? 0 : 10, y, headerW - 20, 26);
    }
}

int TimelineComponent::laneHeight() const
{
    const int n = numLanes();
    if (n <= 0)
        return 0;
    const int maxH = song().isEmpty() ? 44 : ui::board() ? 52 : 64;
    return juce::jlimit (ui::board() && ui::metrics.small ? 10 : 12, maxH, (getHeight() - lanesTop() - (song().isEmpty() ? 44 : 0)) / n);
}

juce::uint32 TimelineComponent::audibleMask() const
{
    juce::uint32 m = 0;
    for (int i = 0; i < std::min (engine.numStems(), 32); ++i)
        if (engine.isStemAudible (i))
            m |= (1u << i);
    return m;
}

bool TimelineComponent::tick()
{
    bool drawn = false;
    refreshItems();
    const double playBar = playViewBar();

    const auto mask = audibleMask();
    if (mask != lastAudible)
    {
        lastAudible = mask;
        repaint (0, lanesTop(), getWidth(), getHeight() - lanesTop());
        drawn = true;
    }

    if (follow && engine.isPlaying() && juce::Time::getMillisecondCounter() > followSuspendedUntil)
    {
        const double anchor = 0.25 * visibleBars();
        if (playBar > viewStartBar + visibleBars() * 0.8 || playBar < viewStartBar)
        {
            viewStartBar = playBar - anchor;
            clampView();
            repaint();
            lastPlayheadX = (int) std::lround (barToX (playBar));
            return true;
        }
    }

    const int x = (int) std::lround (barToX (playBar));
    if (x != lastPlayheadX)
    {
        const int reach = ui::board() ? 9 : 7;
        repaint (lastPlayheadX - reach, 0, 2 * reach, getHeight());
        repaint (x - reach, 0, 2 * reach, getHeight());
        lastPlayheadX = x;
        drawn = true;
    }

    const int current = currentItem() + (arranged ? 100000 : 0); // a switch of view repaints too
    const int pending = pendingItem();
    if (current != lastCurrent || pending != lastPending)
    {
        lastCurrent = current;
        lastPending = pending;
        repaint();
        drawn = true;
    }
    return drawn;
}

// ---------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------

int TimelineComponent::sectionAtBar (double bar) const
{
    return song().sectionIndexAtBar ((int) std::floor (bar));
}

int TimelineComponent::boundaryNear (int x) const
{
    const auto& sections = song().sections;
    int best = -1;
    double reach = ui::board() ? 9.0 : 6.0; // the nearest one: short parts, zoomed out, have their boundaries close
    for (size_t i = 0; i + 1 < sections.size(); ++i)
        if (const double d = std::abs (barToX (sections[i + 1].startBar) - (ui::board() ? 2.0 : 0.0) - x); d <= reach)
        {
            best = (int) i;
            reach = d;
        }
    return best;
}

void TimelineComponent::locateToBar (double bar)
{
    if (arranged)
    {
        // that block first (a part can be in the arrangement more than once), then the exact bar
        const int k = itemAtBar (bar);
        if (k >= 0)
        {
            engine.locateBlock (items[(size_t) k].block);
            const double fb = std::round (viewToFileBar (bar));
            engine.locate (std::max<int64_t> (0, song().tempo.barToSample (fb, sr())));
        }
        return;
    }
    const int64_t sample = std::max<int64_t> (0, song().tempo.barToSample (std::round (bar), sr()));
    engine.locate (sample);
}

void TimelineComponent::edited()
{
    engine.notifyStructureChanged();
    repaint();
    if (onStructureChanged)
        onStructureChanged();
}

// ---------------------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------------------

void TimelineComponent::paint (juce::Graphics& g)
{
    const auto clip = g.getClipBounds();
    refreshItems();
    if (ui::board()) { paintBoard (g, clip); return; }
    g.fillAll (ui::glass ? ui::col::panel : ui::col::bg); // glass: the light behind shows through
    if (clip.getRight() > headerW)
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (headerW, 0, getWidth() - headerW, getHeight());
        paintLanes (g, clip);
        if (clip.getY() < rulerH + sectionH)
        {
            paintSections (g, clip);
            paintRuler (g, clip);
        }
    }
    if (clip.getX() < headerW) // the names stay still while the playhead moves
        paintLaneHeaders (g);
    paintPlayhead (g);

    if (dragIndex >= 0)
    {
        g.setColour (juce::Colours::white);
        g.fillRect ((int) barToX (previewBar) - 1, rulerH, 2, getHeight() - rulerH);
    }
}

void TimelineComponent::paintLanes (juce::Graphics& g, juce::Rectangle<int> clip)
{
    const int top = lanesTop();
    const int n = numLanes();
    const int laneH = laneHeight();
    const int areaH = getHeight() - top;
    const int lanesBottom = n > 0 ? juce::jmin (getHeight(), top + laneH * n) : top;
    const int x0 = juce::jmax (clip.getX(), (int) headerW);
    const int x1 = clip.getRight();
    if (x1 <= x0 || areaH <= 0)
        return;

    const bool drawn = ui::board(); // no fill and no tints on the board: the parts are the lines above
    if (! drawn)
    {
        g.setColour (ui::col::panel);
        g.fillRect (headerW, top, getWidth() - headerW, areaH);
    }

    // section tint behind everything: shows where each part lives, the current one slightly brighter
    const int current = currentItem();
    const auto& sections = song().sections;
    for (size_t i = 0; i < items.size(); ++i)
    {
        const float a = (float) barToX (items[i].start);
        const float b = (float) barToX (items[i].start + items[i].bars);
        if (b < (float) x0 || a > (float) x1)
            continue;
        if (! drawn)
        {
            g.setColour (juce::Colour (sections[(size_t) items[i].section].colour).withAlpha ((int) i == current ? 0.16f : 0.07f));
            g.fillRect (a, (float) top, b - a, (float) areaH);
        }
        if (arranged && i > 0) // where the arrangement jumps in the file: a seam
        {
            g.setColour (drawn ? ui::col::textDim.withAlpha (0.35f) : juce::Colours::black.withAlpha (0.55f));
            g.fillRect (a - (drawn ? 0.5f : 1.0f), (float) top, drawn ? 1.0f : 2.0f, (float) areaH);
        }
    }

    if (n == 0 && sections.empty())
    {
        g.setColour (ui::col::textFaint);
        g.setFont (ui::font (13.0f));
        g.drawText (editMode ? "Premi + Parte per costruire la struttura" : "Solo click e pad. In Edit costruisci la struttura", headerW, top, getWidth() - headerW, areaH,
                    juce::Justification::centred, false);
    }

    // bar grid
    if (pxPerBar >= 5.0 && (! drawn || editMode || song().isEmpty())) // board: only where it is needed to work
    {
        const int beats = juce::jmax (1, song().tempo.timeSignature().counts());
        const bool showBeats = pxPerBar / beats >= 16.0;
        for (int bar = (int) std::floor (xToBar (x0)); barToX (bar) < x1; ++bar)
        {
            const int x = (int) std::lround (barToX (bar));
            if (bar % 4 != 0 && pxPerBar < 22.0)
                continue; // zoomed out: one line every four bars is enough
            g.setColour (juce::Colours::white.withAlpha (bar % 4 == 0 ? 0.08f : 0.035f));
            g.drawVerticalLine (x, (float) top, (float) getHeight());
            if (showBeats)
            {
                g.setColour (juce::Colours::white.withAlpha (0.025f));
                for (int b = 1; b < beats; ++b)
                    g.drawVerticalLine ((int) std::lround (barToX (bar + (double) b / beats)), (float) top, (float) getHeight());
            }
        }
    }

    // empty song: one row per loop lane, a cell per section (filled = the loop plays there)
    if (song().isEmpty())
    {
        static const juce::uint32 laneColours[] = { 0xffe0a96d, 0xff6dc6e0, 0xffb98ee0, 0xff8ee09a, 0xffe08e8e, 0xffe0d26d };
        for (int lane = 0; lane < n; ++lane)
        {
            const auto col = juce::Colour (laneColours[lane % 6]);
            const float y = (float) (top + lane * laneH) + 3.0f, h = (float) laneH - 6.0f;
            for (const auto& item : items)
            {
                const auto& sct = sections[(size_t) item.section];
                const float a = (float) barToX (item.start) + 2.0f, b = (float) barToX (item.start + item.bars) - 2.0f;
                if (b < (float) x0 || a > (float) x1 || b <= a) continue;
                const juce::Rectangle<float> cell (a, y, b - a, h);
                if ((sct.loopMask >> lane) & 1u)
                {
                    g.setColour (col.withAlpha (0.55f));
                    g.fillRoundedRectangle (cell, ui::corner (4.0f));
                    // one tick per loop repetition (bar lines of the loop)
                    g.setColour (juce::Colours::black.withAlpha (0.25f));
                    for (int bar = 1; bar < item.bars; ++bar)
                        g.drawVerticalLine ((int) barToX (item.start + bar), y + h * 0.65f, y + h);
                    g.setColour (juce::Colours::white.withAlpha (0.9f));
                    g.setFont (ui::font (11.0f, true));
                    g.drawText (engine.loopLaneName (lane), cell.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, true);
                }
                else if (editMode)
                {
                    g.setColour (col.withAlpha (0.25f));
                    g.drawRoundedRectangle (cell.reduced (0.5f), ui::corner (4.0f), 1.0f);
                }
            }
        }
        if (n == 0 && ! sections.empty() && editMode)
        {
            g.setColour (ui::col::textFaint);
            g.setFont (ui::font (13.0f));
            g.drawText ("+ Loop per shaker, tamburello, percussioni. Poi accendi le celle",
                        headerW, top + 10, getWidth() - headerW, 30, juce::Justification::centred, true);
        }
    }

    // waveforms: bucket range per visible column (shared by all lanes), then lane by lane
    const auto known = std::find_if (peaks.begin(), peaks.end(), [] (const auto& p) { return p != nullptr && ! p->minimum.empty(); });
    if (! song().isEmpty() && n > 0 && known != peaks.end())
    {
        const auto& ref = **known;
        double bucketsPerSecond = ref.sampleRate / (double) ref.samplesPerBucket;
        const bool wide = bucketsPerSecond * (song().tempo.barToSeconds (1.0) - song().tempo.barToSeconds (0.0)) / pxPerBar > 2.0 * PeakData::coarse;
        if (wide) bucketsPerSecond /= PeakData::coarse; // many buckets in a pixel: the reduced copy is enough
        const auto& tempo = song().tempo;

        struct Range { juce::int64 a, b; };
        std::vector<Range> ranges ((size_t) (x1 - x0), Range { 1, 0 });
        for (int x = x0; x < x1; ++x)
        {
            const double fb = viewToFileBar (xToBar (x)); // arranged: each block shows its own audio
            const double t0 = tempo.barToSeconds (fb);
            const double t1 = tempo.barToSeconds (fb + 1.0 / pxPerBar);
            if (t1 < 0.0)
                continue;
            const auto from = juce::jmax ((juce::int64) 0, (juce::int64) std::floor (t0 * bucketsPerSecond));
            ranges[(size_t) (x - x0)] = { from, juce::jmax (from, (juce::int64) std::ceil (t1 * bucketsPerSecond) - 1) }; // not what comes after the pixel
        }

        for (int lane = 0; lane < n && lane < (int) peaks.size(); ++lane)
        {
            const auto* p = peaks[(size_t) lane].get();
            if (p == nullptr || p->minimum.empty())
                continue;

            const float mid = (float) (top + lane * laneH) + (float) laneH * 0.5f;
            const float half = (float) laneH * 0.5f - 3.0f;
            const auto& lows = wide ? p->coarseMin : p->minimum;
            const auto& highs = wide ? p->coarseMax : p->maximum;
            const juce::int64 count = (juce::int64) lows.size();
            const double own = p->sampleRate / ref.sampleRate; // files of different rates in one song
            const bool audible = engine.isStemAudible (lane);
            if (ui::board()) g.setColour ((ui::glass ? juce::Colour (0xffaab2c0) : juce::Colour (0xff8f8f86)).withAlpha (audible ? 0.72f : 0.25f));
            else g.setColour (audible ? juce::Colour (0xffb9c2cd).withAlpha (0.78f) : juce::Colour (0xff4a5058).withAlpha (0.7f));

            for (int x = x0; x < x1; ++x)
            {
                auto rg = ranges[(size_t) (x - x0)];
                if (std::abs (own - 1.0) > 1.0e-6 && rg.b >= rg.a)
                    rg = { (juce::int64) ((double) rg.a * own), juce::jmax ((juce::int64) ((double) rg.a * own), (juce::int64) std::ceil ((double) (rg.b + 1) * own) - 1) };
                const juce::int64 b1 = juce::jmin (count - 1, rg.b);
                if (rg.a > b1)
                    continue;

                float mn = 0.0f, mx = 0.0f;
                for (juce::int64 b = rg.a; b <= b1; ++b)
                {
                    mn = std::min (mn, lows[(size_t) b]);
                    mx = std::max (mx, highs[(size_t) b]);
                }

                float y0 = mid - mx * half;
                float y1 = mid - mn * half;
                if (y1 - y0 < 1.0f)
                {
                    y0 = mid - 0.5f;
                    y1 = mid + 0.5f;
                }
                g.drawVerticalLine (x, y0, y1);
            }
        }
    }

    juce::ignoreUnused (lanesBottom);
}

void TimelineComponent::paintSections (juce::Graphics& g, juce::Rectangle<int> clip)
{
    const auto& sections = song().sections;
    const int current = currentItem();
    const int pending = pendingItem();

    g.setColour (ui::col::panel);
    g.fillRect (headerW, rulerH, getWidth() - headerW, sectionH);

    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& s = sections[(size_t) items[i].section];
        const float x0 = (float) barToX (items[i].start);
        const float x1 = (float) barToX (items[i].start + items[i].bars);
        if (x1 < (float) clip.getX() || x0 > (float) clip.getRight() || x1 < (float) headerW)
            continue;

        const auto r = juce::Rectangle<float> (std::max (x0, (float) headerW), (float) rulerH + 3.0f,
                                               x1 - std::max (x0, (float) headerW), (float) sectionH - 6.0f);
        auto colour = juce::Colour (s.colour);
        const bool isCurrent = (int) i == current;
        if ((int) i == selected && editMode)
            colour = colour.brighter (0.25f);

        g.setColour (isCurrent ? colour : colour.withAlpha (0.62f));
        g.fillRoundedRectangle (r.reduced (0.5f, 0.0f), ui::corner (4.0f));

        if ((int) i == pending)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (r.reduced (1.5f), ui::corner (4.0f), 2.0f);
        }

        const float visLeft = std::max (r.getX(), (float) headerW);
        const float visRight = std::min (r.getRight(), (float) getWidth());
        const auto visible = juce::Rectangle<float> (visLeft, r.getY(), visRight - visLeft, r.getHeight());
        g.setColour (juce::Colours::white.withAlpha (isCurrent ? 1.0f : 0.92f));
        g.setFont (ui::font (12.5f, true));
        const auto textArea = visible.reduced (7.0f, 0.0f).toNearestInt();
        if (visible.getWidth() > 96.0f)
            g.drawText (juce::String (s.name), textArea, juce::Justification::centredLeft, true);
        else if (visible.getWidth() > 24.0f)
            g.drawText (juce::String (s.shortName), textArea, juce::Justification::centredLeft, true);

        if (editMode && i + 1 < items.size())
        {
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            juce::Path handle;
            const float bx = x1;
            const float by = (float) rulerH + (float) sectionH - 3.0f;
            handle.addTriangle (bx - 5.0f, by, bx + 5.0f, by, bx, by - 7.0f);
            g.fillPath (handle);
        }
    }
}

void TimelineComponent::paintRuler (juce::Graphics& g, juce::Rectangle<int> clip)
{
    g.setColour (editMode ? ui::solid (ui::col::panelHi).overlaidWith (ui::col::warn.withAlpha (0.10f)) : ui::col::panelHi);
    g.fillRect (headerW, 0, getWidth() - headerW, rulerH);
    g.setColour (ui::col::line);
    g.fillRect (headerW, rulerH - 1, getWidth() - headerW, 1);

    int step = 1;
    for (int candidate : { 1, 2, 4, 8, 16, 32, 64, 128 })
    {
        step = candidate;
        if (candidate * pxPerBar >= 46.0)
            break;
    }

    const int beats = juce::jmax (1, song().tempo.timeSignature().counts());
    const bool showBeatTicks = pxPerBar / beats >= 10.0;

    g.setFont (ui::font (10.5f));
    const int firstBar = (int) std::floor (xToBar (clip.getX() - 60) / step) * step;

    for (int bar = firstBar; barToX (bar) < clip.getRight() + 60; bar += step)
    {
        const int x = (int) std::lround (barToX (bar));
        if (x < headerW)
            continue;
        g.setColour (ui::col::textDim.withAlpha (0.8f));
        g.drawVerticalLine (x, (float) rulerH - 11.0f, (float) rulerH - 1.0f);
        g.setColour (ui::col::textDim);
        g.drawText (juce::String (bar + 1), x + 3, 3, 50, 13, juce::Justification::centredLeft, false);

        if (showBeatTicks && step == 1)
        {
            g.setColour (ui::col::textFaint);
            for (int b = 1; b < beats; ++b)
            {
                const int bx = (int) std::lround (barToX (bar + (double) b / beats));
                if (bx >= headerW)
                    g.drawVerticalLine (bx, (float) rulerH - 6.0f, (float) rulerH - 1.0f);
            }
        }
    }

    // bar 1 flag
    const float x1 = (float) barToX (0.0);
    if (x1 >= (float) headerW && x1 < (float) getWidth())
    {
        juce::Path flag;
        flag.addTriangle (x1, 0.0f, x1 + 9.0f, 0.0f, x1, 9.0f);
        g.setColour (ui::col::accent);
        g.fillPath (flag);
        g.fillRect (x1 - 0.5f, 0.0f, 1.5f, (float) rulerH);
    }

    paintGridBox (g);
}

void TimelineComponent::paintGridBox (juce::Graphics& g)
{
    if (editMode && ! song().isEmpty())
    {
        auto box = gridBox();
        g.setColour (ui::col::bg.withAlpha (0.85f));
        g.fillRoundedRectangle (box.toFloat(), ui::corner (3.0f));
        g.setColour (gridLocked ? ui::col::textDim : ui::col::warn);

        const auto c = box.removeFromLeft (20).toFloat().getCentre().translated (2.0f, 0.0f);
        g.fillRoundedRectangle (c.x - 4.0f, c.y - 0.5f, 8.0f, 6.0f, ui::corner (1.0f));
        juce::Path shackle; // open: lifted on one side
        const float up = gridLocked ? 0.0f : 1.5f;
        shackle.startNewSubPath (c.x - 2.5f, c.y - 0.5f);
        shackle.lineTo (c.x - 2.5f, c.y - 2.5f - up);
        shackle.addCentredArc (c.x, c.y - 2.5f - up, 2.5f, 2.5f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi);
        if (gridLocked) shackle.lineTo (c.x + 2.5f, c.y - 0.5f);
        g.strokePath (shackle, juce::PathStrokeType (1.4f));

        g.setFont (ui::font (10.5f, true));
        g.drawText (gridText(), box.withTrimmedRight (6), juce::Justification::centredLeft, true);
    }
}

juce::String TimelineComponent::gridText() const
{
    const auto& t = song().tempo;
    const juce::String dot (juce::CharPointer_UTF8 ("  \xc2\xb7  "));
    return juce::String (t.initialBpm(), 2) + " BPM  " + juce::String (t.timeSignature().numerator) + "/"
         + juce::String (t.timeSignature().denominator) + dot + "battuta 1 a " + juce::String (t.firstBarSeconds(), 3) + " s"
         + (gridLocked ? juce::String() : "      trascina: sposta" + dot + "frecce: 10 ms" + dot + "Shift: BPM" + dot + "Alt: senza snap");
}

juce::Rectangle<int> TimelineComponent::gridBox() const
{
    const int w = juce::jmin (getWidth() - headerW - 20, juce::GlyphArrangement::getStringWidthInt (ui::font (10.5f, true), gridText()) + 30);
    if (ui::board()) return { getWidth() - w, 0, w, 18 };
    return { getWidth() - w - 8, 3, w, rulerH - 8 };
}

void TimelineComponent::setGridLocked (bool locked)
{
    if (gridLocked == locked) return;
    gridLocked = locked;
    repaint();
}

void TimelineComponent::paintLaneHeaders (juce::Graphics& g)
{
    // corner cells above the lane names
    g.setColour (ui::col::panelHi);
    g.fillRect (0, 0, headerW, rulerH);
    g.setColour (ui::col::panel);
    g.fillRect (0, rulerH, headerW, sectionH);
    g.setColour (ui::col::textDim);
    g.setFont (ui::font (11.0f, true));
    // (the corner holds the owner's TIMELINE toggle)
    if (arranged) // the file's own order needs no label
        g.drawText ("Arrangiamento", 10, rulerH, headerW - 14, sectionH, juce::Justification::centredLeft, true);

    const int top = lanesTop();
    const int n = engine.numStems();
    const int laneH = laneHeight();
    g.setColour (ui::col::panel);
    g.fillRect (0, top, headerW, getHeight() - top);

    if (song().isEmpty())
    {
        for (int i = 0; i < engine.numLoopLanes(); ++i)
        {
            const int y = top + i * laneH;
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.drawHorizontalLine (y + laneH - 1, 0.0f, (float) headerW);
            g.setColour (engine.isLoopMuted (i) ? ui::col::textFaint : ui::col::text);
            g.setFont (ui::font (laneH >= 30 ? 12.0f : 10.5f, true));
            g.drawText (engine.loopLaneName (i), 10, y + 2, headerW - 14, laneH >= 30 ? laneH / 2 : laneH - 2,
                        laneH >= 30 ? juce::Justification::bottomLeft : juce::Justification::centredLeft, true);
            if (laneH >= 30)
            {
                g.setColour (ui::col::textFaint);
                g.setFont (ui::font (10.5f));
                g.drawText (engine.loopLaneInfo (i), 10, y + laneH / 2 + 1, headerW - 14, laneH / 2 - 3, juce::Justification::topLeft, true);
            }
        }
        return;
    }

    for (int i = 0; i < n; ++i)
    {
        const int y = top + i * laneH;
        const bool audible = engine.isStemAudible (i);
        // the name only: outputs are the mixer's business
        g.setColour (engine.isStemMissing (i) ? ui::col::hot : audible ? ui::col::text.withAlpha (0.88f) : ui::col::textFaint);
        g.setFont (ui::font (laneH >= 20 ? 12.0f : 10.5f, false));
        g.drawText (engine.stemName (i), 10, y, headerW - 18, laneH - 1, juce::Justification::centredLeft, true);
    }
}

void TimelineComponent::paintPlayhead (juce::Graphics& g)
{
    const double playBar = playViewBar();
    const int x = (int) std::lround (barToX (playBar));
    if (x < headerW || x > getWidth() + 4)
        return;

    g.setColour (juce::Colours::white);
    g.fillRect (x - 1, 0, 2, getHeight());
    juce::Path head;
    head.addTriangle ((float) x - 6.0f, 0.0f, (float) x + 6.0f, 0.0f, (float) x, 9.0f);
    g.fillPath (head);
}

// ---------------------------------------------------------------------------------------
// The board: numbers over the ticks, the parts as coloured lines with their name below, the waves alone, a hand
// in the accent colour
// ---------------------------------------------------------------------------------------
void TimelineComponent::paintBoard (juce::Graphics& g, juce::Rectangle<int> clip)
{
    if (! ui::glass) g.fillAll (ui::col::bg);
    const auto& sections = song().sections;
    const bool small = ui::metrics.small;
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (headerW - 1, 0, getWidth() - headerW + 1, getHeight());
        paintLanes (g, clip);

        // ruler
        int step = 1;
        for (int c : { 1, 2, 4, 8, 16, 32, 64, 128 }) { step = c; if (c * pxPerBar >= 46.0) break; }
        const int beats = juce::jmax (1, song().tempo.timeSignature().counts());
        const int parts = step >= 4 ? 4 : step == 2 ? 2 : beats;
        const float base = (float) rulerH - 4.0f;
        const int first = (int) std::floor (xToBar (clip.getX() - 60) / step) * step;
        g.setFont (ui::px (10.0f, 600));
        const auto minorTick = ui::col::textDim.withAlpha (0.45f);
        for (int bar = first; barToX (bar) < clip.getRight() + 60; bar += step)
        {
            const float x = (float) barToX (bar);
            for (int i = 1; i < parts; ++i)
            {
                const float mx = (float) barToX (bar + (double) step * i / parts);
                if (mx < (float) headerW) continue;
                g.setColour (minorTick);
                g.fillRect (mx, base - 7.0f, 1.0f, 7.0f);
            }
            if (x < (float) headerW - 0.5f) continue;
            g.setColour (ui::col::text);
            g.fillRect (x, base - 12.0f, 2.0f, 12.0f);
            g.setColour (ui::col::textDim);
            g.drawText (juce::String (bar + 1), juce::Rectangle<float> (x + 1.0f, small ? 0.0f : 3.0f, 40.0f, 14.0f), juce::Justification::centredLeft, false);
        }
        if (editMode) // where bar 1 is
        {
            const float x1 = (float) barToX (0.0);
            if (x1 >= (float) headerW)
            {
                juce::Path flag;
                flag.addTriangle (x1, base - 12.0f, x1 + 9.0f, base - 12.0f, x1, base - 3.0f);
                g.setColour (ui::col::accent);
                g.fillPath (flag);
            }
        }

        // parts
        const int current = currentItem(), pending = pendingItem();
        const float ly = (float) rulerH + (small ? 2.0f : 4.0f);
        for (size_t i = 0; i < items.size(); ++i)
        {
            const auto& s = sections[(size_t) items[i].section];
            // while a boundary is dragged the two parts follow it
            const double from = dragIndex >= 0 && (int) i == dragIndex + 1 ? previewBar : items[i].start;
            const double to = dragIndex >= 0 && (int) i == dragIndex ? previewBar : items[i].start + items[i].bars;
            const float a = juce::jmax ((float) headerW, (float) barToX (from)), b = (float) barToX (to);
            if (b + 8.0f < (float) clip.getX() || a > (float) clip.getRight() || b < (float) headerW) continue;
            const float w = juce::jmax (3.0f, b - a - 4.0f);
            const bool now = (int) i == current, chosen = (int) i == selected && editMode;
            const auto c = ui::tint (juce::Colour (s.colour));
            if (editMode) // Edit: a block as high as the row, easy to take; between two parts the handle that moves the boundary
            {
                const juce::Rectangle<float> r (a, (float) rulerH + 2.0f, w, (float) sectionH - 6.0f);
                g.setColour (chosen ? c : c.withAlpha (0.42f));
                g.fillRoundedRectangle (r, juce::jmin (6.0f, w * 0.5f));
                const auto ef = ui::px (12.0f, now || chosen ? 700 : 600);
                const juce::String whole (s.name), little (s.shortName);
                const float room = w - 11.0f;
                const auto& label = juce::GlyphArrangement::getStringWidth (ef, whole) <= room ? whole : little;
                if (juce::GlyphArrangement::getStringWidth (ef, label) <= room)
                {
                    g.setFont (ef);
                    g.setColour (chosen ? ui::ink() : ui::col::text);
                    g.drawText (label, r.withTrimmedLeft (juce::jmin (10.0f, 7.0f + juce::jmax (0.0f, room - juce::GlyphArrangement::getStringWidth (ef, label)))), juce::Justification::centredLeft, false);
                }
                if (i + 1 < items.size())
                {
                    const bool hot = (int) i == hoverBoundary || (int) i == dragIndex;
                    g.setColour (hot ? ui::col::accent : ui::col::text);
                    g.fillRoundedRectangle (juce::Rectangle<float> (hot ? 6.0f : 4.0f, r.getHeight() - (hot ? 0.0f : 6.0f)).withCentre ({ b - 2.0f, r.getCentreY() }), hot ? 3.0f : 2.0f);
                }
                continue;
            }
            g.setColour ((int) i == pending && ! now ? ui::col::text : now ? c.brighter (0.25f) : c); // white: the one it is about to jump to
            g.fillRoundedRectangle (a, ly, w, 4.0f, 2.0f);
            const auto f = ui::px (11.0f, now ? 700 : 600);
            const juce::String full (s.name), brief (s.shortName);
            const auto& name = juce::GlyphArrangement::getStringWidth (f, full) + 4.0f < w ? full : brief;
            if (juce::GlyphArrangement::getStringWidth (f, name) <= w + 3.0f)
            {
                g.setFont (f);
                g.setColour (now ? ui::col::accent : ui::col::text);
                g.drawText (name, juce::Rectangle<float> (a, ly + 7.0f, w + 4.0f, 15.0f), juce::Justification::centredLeft, false);
            }
        }
        paintGridBox (g);
    }

    if (clip.getX() < headerW)
    {
        if (arranged)
        {
            g.setFont (ui::px (11.0f, 600));
            g.setColour (ui::col::textDim);
            g.drawText ("Arrangiamento", 0, rulerH, headerW - 6, sectionH - 4, juce::Justification::centredLeft, true);
        }
        const int top = lanesTop(), laneH = laneHeight();
        const bool loops = song().isEmpty();
        for (int i = 0; i < numLanes(); ++i)
        {
            const auto row = juce::Rectangle<int> (0, top + i * laneH, headerW - 6, laneH);
            const bool audible = loops ? ! engine.isLoopMuted (i) : engine.isStemAudible (i);
            g.setColour (! loops && engine.isStemMissing (i) ? ui::col::hot : ui::col::textDim.withMultipliedAlpha (audible ? 1.0f : 0.5f));
            ui::drawShrunk (g, loops ? engine.loopLaneName (i) : engine.stemName (i), (loops && laneH >= 30 ? row.withTrimmedBottom (laneH / 2 - 2) : row).toFloat(), laneH >= 14 ? 11.0f : 9.5f, 600,
                            loops && laneH >= 30 ? juce::Justification::bottomLeft : juce::Justification::centredLeft, 8.5f);
            if (loops && laneH >= 30)
            {
                g.setFont (ui::px (10.0f, 500));
                g.drawText (engine.loopLaneInfo (i), row.withTrimmedTop (laneH / 2 + 2), juce::Justification::topLeft, true);
            }
        }
    }

    const int x = (int) std::lround (barToX (playViewBar()));
    if (x >= headerW - 1 && x <= getWidth() + 4)
    {
        const float y = (float) rulerH - (small ? 14.0f : 22.0f);
        g.setColour (ui::col::accent);
        g.fillRect ((float) x - 1.5f, y + 6.0f, 3.0f, (float) getHeight() - y - 6.0f);
        g.fillEllipse ((float) x - 6.5f, y, 13.0f, 13.0f);
    }
    if (dragIndex >= 0)
    {
        g.setColour (ui::col::text);
        g.fillRect ((int) barToX (previewBar) - 1, rulerH, 2, getHeight() - rulerH);
    }
}

// ---------------------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------------------

void TimelineComponent::mouseDown (const juce::MouseEvent& e)
{
    refreshItems();
    dragIndex = -1;
    scrubbing = false;
    const auto pos = e.getPosition();

    const int laneH = laneHeight();
    const int lane = laneH > 0 && pos.y >= lanesTop() ? (pos.y - lanesTop()) / laneH : -1;
    const bool loopLane = song().isEmpty() && lane >= 0 && lane < engine.numLoopLanes();

    if (pos.x < headerW)
    {
        if (loopLane && e.mods.isPopupMenu())
        {
            juce::PopupMenu m;
            m.addSectionHeader (engine.loopLaneName (lane) + "  (" + engine.loopLaneInfo (lane) + ")");
            m.addItem (1, "Accendi in tutte le sezioni");
            m.addItem (2, "Spegni in tutte le sezioni");
            m.addSeparator();
            m.addItem (3, "Rimuovi loop");
            juce::Component::SafePointer<TimelineComponent> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options(), [safe, lane] (int r)
            {
                if (safe == nullptr || r == 0) return;
                auto& s = safe->engine.songForEditing();
                if (r == 1 || r == 2)
                {
                    for (int i = 0; i < (int) s.sections.size(); ++i)
                        if ((((s.sections[(size_t) i].loopMask >> lane) & 1u) != 0) != (r == 1))
                            safe->engine.toggleLoopCell (i, lane);
                }
                else if (r == 3)
                    safe->engine.removeLoopLane (lane);
                safe->updateLoopButton();
                safe->repaint();
                if (safe->onLoopsChanged) safe->onLoopsChanged();
            });
        }
        else if (! loopLane && lane >= 0 && lane < engine.numStems())
        {
            // a track's name: move it or take it out of the song
            juce::PopupMenu m;
            const bool stopped = ! engine.isPlaying();
            m.addSectionHeader (engine.stemName (lane));
            m.addItem (4, "Rinomina...");
            m.addItem (1, "Sposta in alto", stopped && lane > 0);
            m.addItem (2, "Sposta in basso", stopped && lane + 1 < engine.numStems());
            m.addSeparator();
            m.addItem (3, "Rimuovi traccia", stopped);
            if (! stopped)
                m.addItem (9, "Ferma per modificare", false);
            juce::Component::SafePointer<TimelineComponent> safe (this);
            m.showMenuAsync (juce::PopupMenu::Options(), [safe, lane] (int r)
            {
                if (safe == nullptr || lane >= safe->engine.numStems()) return;
                if ((r == 1 || r == 2) && safe->onMoveTrack) safe->onMoveTrack (lane, r == 1 ? lane - 1 : lane + 1);
                if (r == 3 && safe->onRemoveTrack) safe->onRemoveTrack (lane);
                if (r == 4 && safe->onRenameTrack) safe->onRenameTrack (lane);
            });
        }
        return;
    }

    if (loopLane && editMode && ! e.mods.isPopupMenu())
    {
        const double bar = xToBar (pos.x);
        const auto& secs = song().sections;
        for (int i = 0; i < (int) secs.size(); ++i)
            if (bar >= secs[(size_t) i].startBar && bar < secs[(size_t) i].endBar())
            {
                engine.toggleLoopCell (i, lane);
                repaint();
                return;
            }
    }

    if (e.mods.isPopupMenu())
    {
        if (editMode && pos.y < rulerH && ! engine.isPlaying() && ! song().isEmpty())
            showRulerMenu (pos.x, e.mods.isAltDown());
        else if (editMode)
            showEditMenu (pos.x);
        return;
    }

    const bool inSectionLane = pos.y >= rulerH && pos.y < rulerH + sectionH;
    if (editMode && ! song().isEmpty() && gridBox().expanded (0, 3).contains (pos))
    {
        setGridLocked (! gridLocked);
        return;
    }
    if (editMode && ! gridLocked && pos.y < rulerH && ! engine.isPlaying() && ! song().isEmpty())
    {
        gridAtDown = song().tempo;
        grabBar = xToBar (pos.x);
        grabSeconds = gridAtDown.barToSeconds (grabBar);
        gridDrag = e.mods.isShiftDown() && grabBar > 0.5 && gridAtDown.tempoChanges().empty() ? GridDrag::Stretch : GridDrag::Move;
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        return;
    }
    if (! inSectionLane)
    {
        if (! engine.isPlaying()) // ruler / lanes: move the playhead (stopped only)
        {
            scrubbing = true;
            locateToBar (xToBar (pos.x));
        }
        return;
    }

    if (editMode)
    {
        const int b = boundaryNear (pos.x);
        if (b >= 0)
        {
            dragIndex = b;
            previewBar = song().sections[(size_t) b + 1].startBar;
            repaint();
            return;
        }
    }

    if (arranged) // a block of the arrangement: jump there (playing) or move the playhead (stopped)
    {
        const int k = itemAtBar (xToBar (pos.x));
        if (k < 0)
            return;
        if (engine.isPlaying())
            engine.requestBlockJump (items[(size_t) k].block);
        else
            engine.locateBlock (items[(size_t) k].block);
        repaint();
        return;
    }

    const int idx = sectionAtBar (xToBar (pos.x));
    if (idx < 0)
        return;

    selected = idx;
    repaint();
    if (! editMode)
    {
        if (engine.isPlaying())
            engine.requestJump (idx);
        else
            engine.locate (song().sectionStartSample (idx, sr()));
    }
}

void TimelineComponent::applyGridDrag (const juce::MouseEvent& e)
{
    auto& tempo = engine.songForEditing().tempo;
    const double b = xToBar (e.x);

    if (gridDrag == GridDrag::Move)
    {
        // the audio grabbed under the mouse follows it: bar 1 moves by the same amount
        double first = grabSeconds - (gridAtDown.barToSeconds (b) - gridAtDown.firstBarSeconds());
        if (! e.mods.isAltDown() && ! onsets.empty()) // snap bar 1 to the nearest click (alt: free)
        {
            const double secondsPerPixel = (gridAtDown.barToSeconds (1.0) - gridAtDown.barToSeconds (0.0)) / pxPerBar;
            const auto it = std::lower_bound (onsets.begin(), onsets.end(), first);
            double best = 1e9;
            for (auto i = it - (it != onsets.begin() ? 1 : 0); i != onsets.end() && i <= it; ++i)
                if (std::abs (*i - first) < std::abs (best - first)) best = *i;
            if (std::abs (best - first) < secondsPerPixel * 10.0)
                first = best;
        }
        tempo.setFirstBarSeconds (first);
    }
    else
    {
        // bar 1 stays, the grabbed point of the audio lands on the bar under the mouse
        const double target = juce::jmax (0.25, b);
        const double secondsPerBar = (grabSeconds - gridAtDown.firstBarSeconds()) / target;
        if (secondsPerBar > 0.05)
            tempo.setInitialBpm (std::round (60.0 * gridAtDown.beatsPerBar() / secondsPerBar * 100.0) / 100.0);
    }
    engine.songForEditing().fitSectionsToAudio();
    engine.notifyStructureChanged();
    repaint();
    if (onGridChanged)
        onGridChanged();
}

void TimelineComponent::showRulerMenu (int x, bool free)
{
    // like Ableton's "Set 1.1.1 here": bar 1 where you clicked (on the nearest click of the song, Alt: exact)
    double at = song().tempo.barToSeconds (xToBar (x));
    if (! free && ! onsets.empty())
    {
        const double secondsPerPixel = (song().tempo.barToSeconds (1.0) - song().tempo.barToSeconds (0.0)) / pxPerBar;
        const auto it = std::lower_bound (onsets.begin(), onsets.end(), at);
        double best = 1e9;
        for (auto i = it - (it != onsets.begin() ? 1 : 0); i != onsets.end() && i <= it; ++i)
            if (std::abs (*i - at) < std::abs (best - at)) best = *i;
        if (std::abs (best - at) < secondsPerPixel * 12.0)
            at = best;
    }
    at = juce::jmax (0.0, at);
    bool before = false;
    for (const auto& sc : song().sections)
        before = before || sc.startBar < 0;

    juce::PopupMenu m;
    if (editMode)
    {
        m.addItem (3, "Griglia bloccata", true, gridLocked);
        m.addSeparator();
    }
    m.addItem (1, "Battuta 1 qui");
    m.addItem (2, "Togli le parti prima della battuta 1", before);
    juce::Component::SafePointer<TimelineComponent> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe, at] (int r)
    {
        if (safe != nullptr && r == 3)
            safe->setGridLocked (! safe->gridLocked);
        if (safe == nullptr || (r != 1 && r != 2) || safe->engine.isPlaying())
            return;
        auto& s = safe->engine.songForEditing();
        if (r == 1) s.setBarOneAt (at);
        else        s.removeBeforeBarOne();
        s.fitSectionsToAudio();
        safe->engine.locate (0);
        safe->engine.notifyStructureChanged();
        safe->refreshItems();
        safe->edited();
        if (safe->onGridChanged)
            safe->onGridChanged();
    });
}

bool TimelineComponent::nudgeGrid (double seconds)
{
    if (song().isEmpty()) // while it plays too: moved by ear against the click
        return true;
    if (gridLocked)
        return false;
    auto& tempo = engine.songForEditing().tempo;
    tempo.setFirstBarSeconds (tempo.firstBarSeconds() + seconds);
    engine.songForEditing().fitSectionsToAudio();
    engine.notifyStructureChanged();
    repaint();
    if (onGridChanged)
        onGridChanged();
    return true;
}

void TimelineComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (gridDrag != GridDrag::None)
    {
        if (e.mouseWasDraggedSinceMouseDown()) // a click with a trembling hand moves nothing
            applyGridDrag (e);
        return;
    }
    if (dragIndex >= 0)
    {
        const auto& sections = song().sections;
        const int lo = sections[(size_t) dragIndex].startBar + 1;
        const int hi = sections[(size_t) dragIndex + 1].endBar() - 1;
        previewBar = juce::jlimit (lo, juce::jmax (lo, hi), (int) std::lround (xToBar (e.x)));
        repaint();
    }
    else if (scrubbing && ! engine.isPlaying())
    {
        locateToBar (xToBar (e.x));
    }
}

void TimelineComponent::mouseUp (const juce::MouseEvent&)
{
    if (gridDrag != GridDrag::None)
    {
        gridDrag = GridDrag::None;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }
    if (dragIndex >= 0)
    {
        if (engine.songForEditing().moveBoundary (dragIndex, previewBar))
            edited();
        dragIndex = -1;
        repaint();
    }
    scrubbing = false;
}

void TimelineComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (editMode && e.x >= headerW && e.y >= rulerH && e.y < rulerH + sectionH)
        showEditMenu (e.x);
}

void TimelineComponent::mouseMove (const juce::MouseEvent& e)
{
    const bool overHandle = editMode && e.x >= headerW && e.y >= rulerH && e.y < rulerH + sectionH && boundaryNear (e.x) >= 0;
    const bool overRuler = editMode && ! gridLocked && e.x >= headerW && e.y < rulerH;
    const bool overLock = editMode && ! song().isEmpty() && gridBox().expanded (0, 3).contains (e.getPosition());
    if (const int over = overHandle ? boundaryNear (e.x) : -1; over != hoverBoundary)
    {
        hoverBoundary = over;
        if (ui::board()) repaint (0, rulerH, getWidth(), sectionH);
    }
    setMouseCursor (overLock ? juce::MouseCursor::PointingHandCursor : overHandle ? juce::MouseCursor::LeftRightResizeCursor
                               : overRuler ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
}

void TimelineComponent::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        zoomBy (std::exp ((double) w.deltaY * 1.5), e.x);
        return;
    }

    const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
    viewStartBar -= (double) d * visibleBars() * 0.4;
    clampView();
    followSuspendedUntil = juce::Time::getMillisecondCounter() + 2500;
    repaint();
}

void TimelineComponent::mouseMagnify (const juce::MouseEvent& e, float scaleFactor)
{
    zoomBy ((double) scaleFactor, e.x);
}

// ---------------------------------------------------------------------------------------
// Editing menu
// ---------------------------------------------------------------------------------------

void TimelineComponent::showEditMenu (int x)
{
    const auto& sections = song().sections;
    const double barAtX = xToBar (x);
    const int idx = sectionAtBar (barAtX);
    const int splitBar = (int) std::lround (barAtX);
    const bool hasSection = idx >= 0;

    juce::PopupMenu partsMenu;
    for (int t = 0; t < pbc::partTypeCount(); ++t)
        partsMenu.addItem (100 + t, juce::String (pbc::partInfo (t).name), hasSection,
                           hasSection && sections[(size_t) idx].part == t);

    juce::PopupMenu newPartMenu;
    for (int t = 0; t < pbc::partTypeCount(); ++t)
        newPartMenu.addItem (200 + t, juce::String (pbc::partInfo (t).name));

    juce::PopupMenu menu;
    menu.addSubMenu ("Nuova parte dalla battuta " + juce::String (splitBar + 1), newPartMenu, hasSection);
    menu.addSeparator();
    menu.addItem (1, "Dividi alla battuta " + juce::String (splitBar + 1),
                  hasSection && splitBar > sections[(size_t) juce::jmax (0, idx)].startBar);
    menu.addItem (2, "Unisci con la successiva", hasSection && (size_t) idx + 1 < sections.size());
    menu.addSeparator();
    menu.addSubMenu ("Parte", partsMenu, hasSection);
    menu.addItem (3, "Nome personalizzato...", hasSection);
    if (song().hasClickTrack())
        menu.addItem (5, "Click di Sequenze", hasSection, hasSection && pbc::usesAppClick (sections[(size_t) idx]));
    menu.addSeparator();
    menu.addItem (4, "Elimina sezione", hasSection && sections.size() > 1);
    const bool empty = song().isEmpty();
    if (empty && hasSection)
    {
        juce::PopupMenu len;
        SectionBar::addLengthMenu (len, 6000, sections[(size_t) idx].lengthBars);
        menu.addSeparator();
        menu.addSubMenu ("Lunghezza", len);
    }

    juce::Component::SafePointer<TimelineComponent> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options(), [safe, idx, splitBar] (int result)
    {
        if (safe == nullptr || result == 0)
            return;

        auto& s = safe->engine.songForEditing();
        bool changed = false;
        if (result == 1)       changed = s.splitSectionAtBar (splitBar);
        else if (result == 2)  changed = s.mergeWithNext (idx);
        else if (result == 3)  safe->askCustomName (idx);
        else if (result == 4)  { changed = s.isEmpty() ? s.deleteSectionRipple (idx) : s.removeSection (idx); safe->selected = -1; }
        else if (result == 5)
        {
            auto& sc = s.sections[(size_t) idx];
            sc.appClick = pbc::usesAppClick (sc) ? 0 : 1;
            changed = true;
        }
        else if (result == 6000) { safe->askLength (idx); return; }
        else if (result > 6000) changed = s.setSectionLength (idx, result - 6000);
        else if (result >= 200) { safe->addPartAtBar (splitBar, result - 200); return; }
        else if (result >= 100) changed = pbc::setSectionPart (s, idx, result - 100);

        if (changed)
            safe->edited();
    });
}

void TimelineComponent::askLength (int sectionIndex)
{
    if (sectionIndex < 0 || (size_t) sectionIndex >= song().sections.size())
        return;
    auto* w = new ui::Dialog ("Lunghezza di " + juce::String (song().sections[(size_t) sectionIndex].name), {}, this);
    w->addTextEditor ("bars", juce::String (song().sections[(size_t) sectionIndex].lengthBars), "Battute");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<TimelineComponent> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, sectionIndex] (int r)
    {
        if (safe != nullptr && r == 1
            && safe->engine.songForEditing().setSectionLength (sectionIndex, w->getTextEditorContents ("bars").getIntValue()))
            safe->edited();
    }), true);
}

void TimelineComponent::askCustomName (int sectionIndex)
{
    if (sectionIndex < 0 || (size_t) sectionIndex >= song().sections.size())
        return;

    auto* w = new ui::Dialog ("Nome della sezione", {}, this);
    w->addTextEditor ("name", juce::String (song().sections[(size_t) sectionIndex].name), "Nome:");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));

    juce::Component::SafePointer<TimelineComponent> safe (this);
    w->enterModalState (true,
                        juce::ModalCallbackFunction::create ([safe, w, sectionIndex] (int result)
                        {
                            if (safe == nullptr || result != 1)
                                return;

                            const auto text = w->getTextEditorContents ("name").trim();
                            if (text.isEmpty())
                                return;

                            auto& s = safe->engine.songForEditing();
                            if (s.renameSection (sectionIndex, text.toStdString(), text.substring (0, 2).toStdString()))
                            {
                                s.sections[(size_t) sectionIndex].part = -1;
                                pbc::renumberParts (s);
                                safe->edited();
                            }
                        }),
                        true);
}
