#include <algorithm>
#include "SectionBar.h"
#include "Parts.h"

SectionBar::SectionBar (AudioEngine& e) : engine (e)
{
    setOpaque (true);
    arrangementButton.setFontSize (11.0f);
    arrangementButton.setBare (true);
    arrangementButton.setIcon (ui::IconButton::Icon::TriDown); // a list opens
    arrangementButton.setToggleable (true);
    arrangementButton.setOnColour (ui::col::warn);
    arrangementButton.setTooltip ("Arrangiamento. Sui blocchi: tasto destro per modificare, trascina per spostare, + per aggiungere");
    arrangementButton.onClick = [this] { showArrangementMenu(); };
    addAndMakeVisible (arrangementButton);
}

void SectionBar::resized()
{
    if (ui::board())
    {
        k = juce::jlimit (1.0f, 1.9f, (float) (getHeight() - 16) / 62.0f);
        chipW = juce::roundToInt (118.0f * juce::jmin (k, 1.35f));
        gap = 10;
        cardW = 96;
        arrW = getWidth() < 900 ? 100 : 130;
        arrangementButton.setFontSize (13.0f);
        arrangementButton.setTriAfter (true);
        // in the middle of what is left between the blocks and the edge of the card (16 px further right)
        const int half = getWidth() - (chipsRight() + getWidth() + 16) / 2;
        arrangementButton.setBounds (getWidth() - 2 * half, getHeight() / 2 - 17, 2 * half, 34);
        clampScroll();
        return;
    }
    gap = 6;
    k = juce::jlimit (1.0f, 1.9f, (float) getHeight() / (float) preferredHeight);
    chipW = juce::roundToInt (128.0f * juce::jmin (k, 1.3f)); // taller blocks, only a bit wider: more fit in a row
    arrW = juce::roundToInt (150.0f * juce::jmin (k, 1.3f));
    cardW = arrW - 4; // + 12 up to the first block = the 8 after the last one
    arrangementButton.setTriAfter (false);
    arrangementButton.setFontSize (11.0f * juce::jmin (k, 1.4f));
    arrangementButton.setBounds (getWidth() - arrW, 8, arrW, getHeight() - 16);
    clampScroll();
}

void SectionBar::clampScroll()
{
    const int n = (int) engine.playBlocks().size() + (editMode ? 1 : 0); // + the "+" chip
    const float content = (float) (n * (chipW + gap));
    const float view = (float) (chipsRight() - cardW - 12);
    scrollX = juce::jlimit (0.0f, juce::jmax (0.0f, content - view), scrollX);
}

juce::String SectionBar::blockName (int k) const
{
    const auto& b = engine.playBlocks();
    const auto& sections = engine.getSong().sections;
    if (k < 0 || k >= (int) b.size() || b[(size_t) k].section < 0 || (size_t) b[(size_t) k].section >= sections.size())
        return {};
    return juce::String (sections[(size_t) b[(size_t) k].section].name);
}

bool SectionBar::blinkOn()
{
    return (juce::Time::getMillisecondCounter() / 350) % 2 == 0;
}

juce::Rectangle<float> SectionBar::loopIconBounds (int k) const
{
    if (ui::board()) return juce::Rectangle<float> (chipX (k) + (float) chipW - 30.0f * juce::jmin (this->k, 1.4f), 16.0f, 18.0f, 18.0f).withSize (18.0f * juce::jmin (this->k, 1.4f), 18.0f * juce::jmin (this->k, 1.4f));
    return { chipX (k) + (float) chipW - 38.0f * this->k, 8.0f + 4.0f * this->k, 30.0f * this->k, 19.0f * this->k };
}

void SectionBar::drawLoopIcon (juce::Graphics& g, juce::Rectangle<float> r, bool on)
{
    // the classic loop symbol: a rounded loop with a small arrow head, bright white when on
    const auto c = r.reduced (2.0f, 2.5f);
    const float th = on ? 3.2f : 2.4f;
    const float rad = c.getHeight() * 0.5f;
    juce::Path p;
    p.startNewSubPath (c.getCentreX() - 2.0f, c.getBottom());
    p.lineTo (c.getX() + rad, c.getBottom());
    p.addArc (c.getX(), c.getY(), rad * 2.0f, c.getHeight(), juce::MathConstants<float>::pi, juce::MathConstants<float>::twoPi);
    p.lineTo (c.getRight() - rad, c.getY());
    p.addArc (c.getRight() - rad * 2.0f, c.getY(), rad * 2.0f, c.getHeight(), 0.0f, juce::MathConstants<float>::pi);
    p.lineTo (c.getCentreX() + 3.0f, c.getBottom());
    g.setColour (on ? juce::Colours::white : juce::Colours::white.withAlpha (0.70f));
    g.strokePath (p, juce::PathStrokeType (th, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    juce::Path head; // arrow pointing left, at the gap
    const float hx = c.getCentreX() - 2.5f, hy = c.getBottom();
    const float hs = on ? 5.2f : 4.6f;
    head.addTriangle (hx - hs, hy, hx + hs * 0.4f, hy - hs, hx + hs * 0.4f, hy + hs);
    g.fillPath (head);
}

juce::String SectionBar::cardTitle() const
{
    if (engine.isSequenceFaded() && engine.isPlaying())
        return engine.isManualJumpPending() ? "Riparte da" : "Sequenza in fade";
    if (engine.isBlockLooped (engine.currentBlock()))
        return engine.isPlaying() ? "Ripete" : "Pronto, ripete";
    if (engine.pendingJumpBlock() >= 0)
        return "Prossima";
    return engine.isPlaying() ? "Ora" : "Pronto";
}

juce::String SectionBar::cardMain() const
{
    const int pending = engine.pendingJumpBlock();
    if (pending >= 0 && pending != engine.currentBlock())
        return blockName (pending);
    const auto name = blockName (engine.currentBlock());
    return name.isNotEmpty() ? name : juce::String ("Nessuna sezione");
}

juce::String SectionBar::cardSub() const
{
    if (engine.isSequenceFaded() && engine.isPlaying() && ! engine.isManualJumpPending())
        return "il click continua: scegli un blocco";
    if (engine.isBlockLooped (engine.currentBlock()) && engine.pendingJumpBlock() == engine.currentBlock())
        return "si ripete ancora una volta";
    if (engine.pendingJumpBlock() >= 0)
    {
        const double beats = engine.pendingJumpBeatsRemaining();
        if (beats < 0.0)
            return "in preparazione...";
        const int whole = (int) std::ceil (beats - 0.01);
        return "tra " + juce::String (whole) + (whole == 1 ? " battito" : " battiti");
    }
    const int current = engine.currentBlock();
    if (engine.isPlaying() && current + 1 < (int) engine.playBlocks().size())
        return "poi: " + blockName (current + 1);
    return {};
}

float SectionBar::blockProgress (int i) const
{
    const auto& bl = engine.playBlocks();
    if (i < 0 || i >= (int) bl.size() || bl[(size_t) i].end <= bl[(size_t) i].start)
        return -1.0f;
    const int64_t pos = engine.positionSmooth();
    if (! engine.isPlaying() && pos <= bl[(size_t) i].start)
        return -1.0f; // stopped at the top of the block: nothing to show
    return juce::jlimit (0.0f, 1.0f, (float) (pos - bl[(size_t) i].start) / (float) (bl[(size_t) i].end - bl[(size_t) i].start));
}

juce::Rectangle<int> SectionBar::chipArea (int i) const
{
    return juce::Rectangle<float> (chipX (i), 0.0f, (float) chipW, (float) getHeight()).toNearestInt().expanded (6, 0);
}

void SectionBar::setHover (int i)
{
    if (i == hoverChip) return;
    if (hoverChip >= 0) repaint (chipArea (hoverChip));
    if (i >= 0) repaint (chipArea (i));
    hoverChip = i;
}

bool SectionBar::tick()
{
    bool drawn = false;
    // the mini playhead moves with the screen: repaint just the block that is playing
    const int current = engine.currentBlock();
    const float prog = blockProgress (current);
    const int px = prog < 0.0f ? -1 : (int) (prog * (float) chipW);
    if (px != lastProgressPx && current >= 0)
    {
        repaint (chipArea (current));
        drawn = true;
    }
    lastProgressPx = px;

    // the texts: thirty times a second are plenty
    const auto now = juce::Time::getMillisecondCounter();
    if (current == lastCurrent && now - lastTextMs < 32)
        return drawn;
    lastTextMs = now;

    const auto& song = engine.getSong();
    const juce::String arrName = song.activeArrangement >= 0 ? juce::String (song.arrangements[(size_t) song.activeArrangement].name)
                                                             : juce::String ("Originale");
    juce::String loops;
    bool anyLoop = false;
    for (int i = 0; i < (int) engine.playBlocks().size(); ++i)
    {
        loops << (engine.isBlockLooped (i) ? "1" : "0");
        anyLoop |= engine.isBlockLooped (i);
    }
    if (anyLoop) // blinking: repaint on every phase change
        loops << (blinkOn() ? "+" : "-");
    const auto card = cardTitle() + "|" + cardMain() + "|" + cardSub();
    if (card != lastCard)
    {
        lastCard = card;
        repaint (0, 0, cardW + 8, getHeight());
        drawn = true;
    }
    const auto key = arrName + "|" + loops + "|" + juce::String (engine.pendingJumpBlock());

    if (engine.isPlaying() && current != lastCurrent && current >= 0)
    {
        const float chipLeft = (float) (current * (chipW + gap));
        const float view = (float) (chipsRight() - cardW - 12);
        if (chipLeft < scrollX || chipLeft + chipW > scrollX + view)
        {
            scrollX = chipLeft - 2.0f * (chipW + gap);
            clampScroll();
        }
    }
    if (current != lastCurrent) lastKey = {}; // stopped too: the block we left must go dark
    lastCurrent = current;

    if (key != lastKey)
    {
        lastKey = key;
        arrangementButton.setText (arrName);
        arrangementButton.setOn (song.activeArrangement >= 0);
        repaint();
        drawn = true;
    }
    return drawn;
}

int SectionBar::chipIndexAt (int x) const
{
    const int local = x - (cardW + 12);
    if (local < 0 || x >= chipsRight())
        return -1;
    const int i = (int) std::floor (((float) local + scrollX) / (float) (chipW + gap));
    const float within = std::fmod ((float) local + scrollX, (float) (chipW + gap));
    if (within > (float) chipW)
        return -1;
    return (i >= 0 && i < (int) engine.playBlocks().size() + (editMode ? 1 : 0)) ? i : -1;
}

// The board: dark blocks with a line in the part's colour, the one that plays full of the accent colour
void SectionBar::paintBoard (juce::Graphics& g)
{
    if (! ui::glass) g.fillAll (ui::col::bg);
    const auto& sections = engine.getSong().sections;
    const auto& blocks = engine.playBlocks();
    const int current = engine.currentBlock(), pending = engine.pendingJumpBlock();
    const auto clip = g.getClipBounds();
    const float h = (float) getHeight(), rad = 14.0f, tk = juce::jmin (k, 1.7f);
    auto paintChips = [&] (juce::Rectangle<int> part, const juce::Image* mask)
    {
        if (! part.intersects (clip)) return;
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (part);
        if (mask != nullptr)
            g.reduceClipRegion (*mask, juce::AffineTransform::scale ((float) part.getWidth() / (float) mask->getWidth(), (float) part.getHeight() / (float) mask->getHeight())
                                                             .translated ((float) part.getX(), (float) part.getY()));
        for (int i = 0; i <= (int) blocks.size(); ++i)
        {
            const float x = chipX (i);
            if (x > (float) part.getRight() + 8.0f || x + (float) chipW < (float) part.getX() - 8.0f) continue;
            if (x > (float) clip.getRight() + 8.0f || x + (float) chipW < (float) clip.getX() - 8.0f) continue;
            const auto r = juce::Rectangle<float> (x, 8.0f, (float) chipW, h - 16.0f);
            if (i == (int) blocks.size())
            {
                if (! editMode) break;
                if (sections.empty() && ! engine.getSong().isEmpty()) break;
                const auto plus = r.withWidth (44.0f * juce::jmin (k, 1.3f));
                g.setColour (i == hoverChip ? ui::col::raised : ui::col::panelHi);
                g.fillRoundedRectangle (plus, rad);
                g.setColour (ui::col::textDim);
                g.setFont (ui::px (20.0f * tk, 500));
                g.drawText ("+", plus, juce::Justification::centred);
                continue;
            }
            const int sec = blocks[(size_t) i].section;
            if (sec < 0 || (size_t) sec >= sections.size()) continue;
            const auto& s = sections[(size_t) sec];
            const bool now = i == current, looped = engine.isBlockLooped (i), flash = looped && blinkOn();
            g.setColour (now ? (flash ? ui::col::accent.brighter (0.5f) : ui::col::accent) : i == hoverChip || flash ? ui::col::raised : ui::col::panelHi);
            g.fillRoundedRectangle (r, rad);
            if (now)
                if (const auto p = blockProgress (i); p >= 0.0f) // where we are inside the block: what is played, a touch darker, up to a line
                {
                    const float px = r.getX() + 3.0f + p * (r.getWidth() - 6.0f);
                    const juce::Graphics::ScopedSaveState inner (g);
                    juce::Path shape;
                    shape.addRoundedRectangle (r, rad);
                    g.reduceClipRegion (shape);
                    g.setColour (juce::Colours::black.withAlpha (0.13f));
                    g.fillRect (r.withRight (px));
                    g.setColour (ui::ink());
                    g.fillRect (px - 1.0f, r.getY(), 2.0f, r.getHeight());
                }
            if (i == pending || (looped && ! now))
            {
                g.setColour (i == pending ? ui::col::text : ui::col::accent.withAlpha (flash ? 1.0f : 0.5f));
                g.drawRoundedRectangle (r.reduced (1.0f), rad - 1.0f, 2.0f);
            }
            if (i > 0 && blocks[(size_t) i - 1].end != blocks[(size_t) i].start) // a jump before this block
            {
                g.setColour (ui::col::warn);
                g.fillEllipse (r.getX() - (float) gap * 0.5f - 3.0f, r.getCentreY() - 3.0f, 6.0f, 6.0f);
            }
            const float tx = r.getX() + 14.0f, tw = r.getRight() - tx - 6.0f;
            const float mid = r.getCentreY() - 31.0f * tk; // the text as in a block of 62, bigger with it
            g.setColour (now ? ui::ink().withAlpha (0.78f) : ui::col::textDim);
            g.setFont (ui::px (11.0f * tk, 600));
            g.drawText (juce::String (i + 1) + "   " + juce::String (s.lengthBars) + " bt", juce::Rectangle<float> (tx, mid + 8.0f * tk, tw, 15.0f * tk), juce::Justification::centredLeft, false);
            g.setColour (now ? ui::ink() : ui::col::text);
            ui::drawShrunk (g, juce::String (s.name), juce::Rectangle<float> (tx, mid + 28.0f * tk, tw, 22.0f * tk), 16.0f * tk, 700, juce::Justification::centredLeft, 11.0f * tk);
            if (! now)
            {
                g.setColour (ui::tint (juce::Colour (s.colour)));
                g.fillRoundedRectangle (tx, r.getBottom() - 9.0f, r.getWidth() - 28.0f, 3.0f, 1.5f);
            }
            if (looped || now || i == hoverChip)
            {
                const auto icon = loopIconBounds (i);
                if (looped) // on: white and blinking, on a dark disc so that it stands out on the lit block too
                {
                    g.setColour (juce::Colour (0xff101010));
                    g.fillEllipse (icon.expanded (icon.getWidth() * 0.24f));
                    g.setColour (juce::Colours::white.withAlpha (flash ? 1.0f : 0.25f));
                }
                else g.setColour ((now ? ui::ink() : ui::col::text).withAlpha (0.75f));
                ui::drawRepeat (g, icon);
            }
            if (dragging && i == dragFrom)
            {
                g.setColour (ui::col::bg.withAlpha (0.55f));
                g.fillRoundedRectangle (r, rad);
            }
        }
        if (dragging && dropAt >= 0)
        {
            g.setColour (ui::col::accent);
            g.fillRect (chipX (dropAt) - (float) gap * 0.5f - 1.5f, 4.0f, 3.0f, h - 8.0f);
        }
    };
    {
        // where the row goes on, the blocks fade out instead of being cut
        static const auto ramp = [] (bool toRight)
        {
            juce::Image m (juce::Image::ARGB, 64, 4, true);
            for (int x = 0; x < 64; ++x)
            {
                const float t = ((float) (toRight ? 63 - x : x) + 0.5f) / 64.0f;
                for (int y = 0; y < 4; ++y) m.setPixelAt (x, y, juce::Colours::white.withAlpha (t * t * (3.0f - 2.0f * t)));
            }
            return m;
        };
        static const juce::Image out = ramp (true), in = ramp (false);
        auto row = juce::Rectangle<int> (cardW + 12, 0, chipsRight() - cardW - 12, getHeight());
        constexpr int soft = 56;
        const float content = (float) (((int) blocks.size() + (editMode ? 1 : 0)) * (chipW + gap));
        if (scrollX > 0.5f) paintChips (row.removeFromLeft (soft), &in);
        if (content - scrollX > (float) row.getRight() - (float) (cardW + 12) + 0.5f) paintChips (row.removeFromRight (soft), &out);
        paintChips (row, nullptr);
    }
    if (clip.getX() > cardW + 8) return;
    // what plays, what comes next
    const bool next = pending >= 0;
    const float y = h * 0.5f - 27.0f * juce::jmin (k, 1.4f), z = juce::jmin (k, 1.4f);
    g.setColour (next ? ui::col::accent : ui::col::textDim);
    g.setFont (ui::px (12.0f * z, 600));
    g.drawText (cardTitle(), juce::Rectangle<float> (0.0f, y, 104.0f, 16.0f * z), juce::Justification::centredLeft, true);
    g.setColour (next ? ui::col::accent : ui::col::text);
    ui::drawShrunk (g, cardMain(), juce::Rectangle<float> (0.0f, y + 18.0f * z, 102.0f, 24.0f * z), 18.0f * juce::jmin (k, 1.15f), 700, juce::Justification::centredLeft, 11.0f);
    g.setColour (ui::col::textDim);
    ui::drawShrunk (g, cardSub(), juce::Rectangle<float> (0.0f, y + 43.0f * z, 102.0f, 14.0f), 11.0f, 500, juce::Justification::centredLeft, 9.0f);
}

void SectionBar::paint (juce::Graphics& g)
{
    if (ui::board()) { paintBoard (g); return; }
    if (! ui::glass)
        g.fillAll (ui::col::bg);

    const auto& sections = engine.getSong().sections;
    const auto& blocks = engine.playBlocks();
    const int current = engine.currentBlock();
    const int pending = engine.pendingJumpBlock();
    const int h = getHeight();

    const auto clip = g.getClipBounds();
    g.saveState();
    g.reduceClipRegion (cardW + 12, 0, chipsRight() - cardW - 12, h);
    for (int i = 0; i <= (int) blocks.size(); ++i)
    {
        const float x = chipX (i);
        if (x > (float) clip.getRight() + 8.0f || x + (float) chipW < (float) clip.getX() - 8.0f)
            continue;
        const auto r = juce::Rectangle<float> (x, 8.0f, (float) chipW, (float) h - 16.0f);

        if (i == (int) blocks.size()) // "+" chip
        {
            if (! editMode) break;
            if (engine.getSong().sections.empty() && ! engine.getSong().isEmpty()) break;
            g.setColour (ui::col::panelHi.withMultipliedAlpha (i == hoverChip ? 1.0f : 0.6f));
            g.fillRoundedRectangle (r.withWidth (44.0f * k), ui::corner (7.0f));
            g.setColour (ui::col::textDim);
            g.setFont (ui::font (20.0f * k));
            g.drawText ("+", r.withWidth (44.0f * k), juce::Justification::centred);
            continue;
        }

        const int sec = blocks[(size_t) i].section;
        if (sec < 0 || (size_t) sec >= sections.size()) continue;
        const auto colour = juce::Colour (sections[(size_t) sec].colour);
        const bool isCurrent = i == current;
        // a jump (not the natural continuation of the file) before this block
        const bool joined = i > 0 && blocks[(size_t) i - 1].end != blocks[(size_t) i].start;

        g.setColour (isCurrent ? colour : colour.withAlpha (i == hoverChip ? 0.42f : 0.28f));
        g.fillRoundedRectangle (r, ui::corner (7.0f));
        if (i == pending)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (r.reduced (1.5f), ui::corner (6.0f), 2.0f);
        }
        if (dragging && i == dragFrom)
        {
            g.setColour (ui::col::bg.withAlpha (0.55f));
            g.fillRoundedRectangle (r, ui::corner (7.0f));
        }
        if (joined)
        {
            g.setColour (ui::col::warn);
            g.fillEllipse (r.getX() - (float) gap * 0.5f - 3.0f, r.getCentreY() - 3.0f, 6.0f, 6.0f);
        }

        const float rh = r.getHeight();
        const float topH = juce::jmin (19.0f, rh * 0.24f), nameH = juce::jmin (34.0f, rh * 0.44f);
        const float tx = r.getX() + juce::jmin (12.0f, rh * 0.2f);
        const auto topRow = juce::Rectangle<float> (tx, r.getY() + rh * 0.12f, r.getWidth() * 0.6f, topH);
        const auto nameRow = juce::Rectangle<float> (tx, r.getBottom() - rh * 0.12f - nameH, r.getRight() - tx - 6.0f, nameH);
        g.setColour (juce::Colours::white.withAlpha (isCurrent ? 0.85f : 0.55f));
        g.setFont (ui::font (topH * 0.80f, true));
        g.drawText (juce::String (i + 1) + "   " + juce::String (sections[(size_t) sec].lengthBars) + " bt", topRow, juce::Justification::centredLeft, false);
        const bool looped = engine.isBlockLooped (i);
        if (looped && blinkOn()) // repeat on: the whole block blinks, visible at a glance
        {
            g.setColour (juce::Colours::white.withAlpha (0.22f));
            g.fillRoundedRectangle (r, ui::corner (7.0f));
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (r.reduced (1.0f), ui::corner (6.0f), 2.5f);
        }
        if (looped || isCurrent || i == hoverChip) // the repeat symbol: where it can be of use, not on every block
            drawLoopIcon (g, loopIconBounds (i), looped && blinkOn());

        g.setColour (juce::Colours::white.withAlpha (isCurrent ? 1.0f : 0.9f));
        g.setFont (ui::font (nameH * 0.72f, true)); // big blocks: the name readable from the keys
        g.drawText (juce::String (sections[(size_t) sec].name), nameRow, juce::Justification::centredLeft, true);

        if (isCurrent) // a mini playhead: where we are inside the block
            if (auto p = blockProgress (i); p >= 0.0f)
            {
                const float px = r.getX() + 3.0f + p * (r.getWidth() - 6.0f);
                g.setColour (juce::Colours::black.withAlpha (0.10f)); // what has been played, a touch darker
                g.fillRoundedRectangle (r.withRight (px), ui::corner (7.0f));
                g.setColour (juce::Colours::black.withAlpha (0.35f));
                g.fillRect (px - 0.5f, r.getY() + 2.0f, 3.0f, r.getHeight() - 4.0f);
                g.setColour (juce::Colours::white);
                g.fillRect (px - 1.0f, r.getY() + 2.0f, 2.0f, r.getHeight() - 4.0f);
                juce::Path tri;
                const float t = 4.5f * juce::jmin (k, 1.4f);
                tri.addTriangle (px - t, r.getY() + 1.0f, px + t, r.getY() + 1.0f, px, r.getY() + 1.0f + t * 1.3f);
                g.fillPath (tri);
            }
    }
    if (dragging && dropAt >= 0)
    {
        g.setColour (ui::col::accent);
        g.fillRect (chipX (dropAt) - (float) gap * 0.5f - 1.5f, 4.0f, 3.0f, (float) h - 8.0f);
    }
    g.restoreState();

    // what plays now and what comes next: text only, tinted when a jump is waiting
    if (clip.getX() > cardW + 8)
        return;
    const auto card = juce::Rectangle<float> (0.0f, 4.0f, (float) cardW, (float) h - 8.0f);
    const bool next = pending >= 0;

    // three rows in proportion to the card's height: small label, the part, what comes next
    const auto rows = textRows (card);
    g.setColour (next ? ui::col::accent : ui::col::textDim);
    g.setFont (ui::font (rows[0].getHeight() * 0.82f, true));
    g.drawText (cardTitle(), rows[0], juce::Justification::centredLeft, true);

    g.setColour (next ? ui::col::accent : ui::col::text);
    g.setFont (ui::font (rows[1].getHeight() * 0.80f, true));
    g.drawFittedText (cardMain(), rows[1].toNearestInt(), juce::Justification::centredLeft, 1, 0.65f);

    g.setColour (ui::col::textDim);
    g.setFont (ui::font (rows[2].getHeight() * 0.85f));
    g.drawText (cardSub(), rows[2], juce::Justification::centredLeft, true);
}

std::array<juce::Rectangle<float>, 3> SectionBar::textRows (juce::Rectangle<float> box) const
{
    // top label, main line, bottom line: the same proportions at any size (no overlaps)
    const float hh = box.getHeight();
    const auto inner = box.withTrimmedLeft (2.0f); // in line with the song's title and the names of the tracks
    const float topH = juce::jmin (19.0f, hh * 0.23f), mainH = juce::jmin (32.0f, hh * 0.40f), subH = juce::jmin (15.0f, hh * 0.22f);
    const float gapV = (hh - topH - mainH - subH) / 4.0f;
    const float y0 = box.getY() + gapV;
    return { inner.withY (y0).withHeight (topH),
             inner.withY (y0 + topH + gapV).withHeight (mainH),
             inner.withY (y0 + topH + mainH + 2.0f * gapV).withHeight (subH) };
}

// ---------------------------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------------------------

void SectionBar::editBlocks (std::function<int (std::vector<int>&)> edit)
{
    auto& song = engine.songForEditing();
    song.ensureSectionIds();
    auto& arr = song.editableArrangement();
    const int shift = edit (arr.blocks);
    engine.arrangementChanged (shift);
    lastKey = {};
    clampScroll();
    repaint();
    if (onArrangementEdited) onArrangementEdited();
}

void SectionBar::addSectionMenu (juce::PopupMenu& m, int baseId) const
{
    const auto& sections = engine.getSong().sections;
    for (size_t i = 0; i < sections.size(); ++i)
        m.addItem (baseId + (int) i, juce::String (sections[i].name) + "   (" + juce::String (sections[i].lengthBars) + (sections[i].lengthBars == 1 ? " battuta)" : " battute)"));
}

void SectionBar::addNewPartMenu (juce::PopupMenu& m, int baseId) const
{
    for (int t = 0; t < pbc::partTypeCount(); ++t)
        if (t != pbc::CountIn)
            m.addItem (baseId + t, juce::String (pbc::partInfo (t).name));
}

void SectionBar::structureEdited()
{
    engine.notifyStructureChanged();
    lastKey = {};
    clampScroll();
    repaint();
    if (onArrangementEdited) onArrangementEdited();
}

void SectionBar::addLengthMenu (juce::PopupMenu& m, int baseId, int current)
{
    for (int b : { 1, 2, 4, 6, 8, 12, 16, 24, 32 })
        m.addItem (baseId + b, juce::String (b) + (b == 1 ? " battuta" : " battute"), true, b == current);
    m.addSeparator();
    m.addItem (baseId, "Altro...");
}

void SectionBar::askLength (int sectionIndex)
{
    const auto& secs = engine.getSong().sections;
    if (sectionIndex < 0 || (size_t) sectionIndex >= secs.size()) return;
    auto* w = new ui::Dialog ("Lunghezza di " + juce::String (secs[(size_t) sectionIndex].name), {}, this);
    w->addTextEditor ("bars", juce::String (secs[(size_t) sectionIndex].lengthBars), "Battute");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<SectionBar> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w, sectionIndex] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const int bars = w->getTextEditorContents ("bars").getIntValue();
        if (safe->engine.songForEditing().setSectionLength (sectionIndex, bars))
            safe->structureEdited();
    }), true);
}

int SectionBar::appendNewSection (int part)
{
    auto& song = engine.songForEditing();
    pbc::Section sc;
    sc.startBar = song.sections.empty() ? 0 : song.sections.back().endBar();
    sc.lengthBars = 8;
    song.sections.push_back (sc);
    pbc::setSectionPart (song, (int) song.sections.size() - 1, part);
    song.ensureSectionIds();
    return song.sections.back().id;
}

void SectionBar::showBlockMenu (int k)
{
    const int n = (int) engine.playBlocks().size();
    juce::PopupMenu insertAfter, insertBefore;
    const bool empty = engine.getSong().isEmpty();
    if (empty)
    {
        juce::PopupMenu newAfter, newBefore;
        addNewPartMenu (newAfter, 3000);
        addNewPartMenu (newBefore, 4000);
        insertAfter.addSubMenu ("Parte nuova", newAfter);
        insertBefore.addSubMenu ("Parte nuova", newBefore);
        insertAfter.addSeparator();
        insertBefore.addSeparator();
        insertAfter.addSectionHeader ("Ripeti una parte");
        insertBefore.addSectionHeader ("Ripeti una parte");
    }
    addSectionMenu (insertAfter, 1000);
    addSectionMenu (insertBefore, 2000);

    juce::PopupMenu m;
    m.addSectionHeader (juce::String (k + 1) + ". " + blockName (k));
    m.addItem (5, "Ripeti una volta", true, engine.isBlockLooped (k));
    if (engine.getSong().hasClickTrack() && k >= 0 && k < n)
        m.addItem (6, "Click di Sequenze", true, pbc::usesAppClick (engine.getSong().sections[(size_t) engine.playBlocks()[(size_t) k].section]));
    m.addItem (1, "Duplica (ripeti subito dopo)");
    m.addItem (2, empty ? "Elimina" : "Togli dall'arrangiamento", n > 1);
    if (empty && k >= 0 && k < n)
    {
        juce::PopupMenu len;
        const int sec = engine.playBlocks()[(size_t) k].section;
        addLengthMenu (len, 6000, engine.getSong().sections[(size_t) sec].lengthBars);
        m.addSubMenu ("Lunghezza", len);
    }
    m.addSeparator();
    m.addSubMenu ("Inserisci dopo", insertAfter);
    m.addSubMenu ("Inserisci prima", insertBefore);
    m.addSeparator();
    m.addItem (3, "Sposta a sinistra", k > 0);
    m.addItem (4, "Sposta a destra", k + 1 < n);

    juce::Component::SafePointer<SectionBar> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe, k] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        if (k < 0 || k >= (int) self.engine.playBlocks().size()) return; // another song came in while the menu was open
        const int cur = self.engine.currentBlock();
        const auto& sections = self.engine.getSong().sections;
        if ((r >= 1000 && r < 3000) && (size_t) (r % 1000) >= sections.size()) return;
        auto idOf = [&] (int sectionIndex) { return sections[(size_t) sectionIndex].id; };

        if (r == 5) { self.engine.toggleBlockLoop (k); self.lastKey = {}; self.repaint(); return; }
        if (r == 6)
        {
            auto& sc = self.engine.songForEditing().sections[(size_t) self.engine.playBlocks()[(size_t) k].section];
            sc.appClick = pbc::usesAppClick (sc) ? 0 : 1;
            self.structureEdited();
            return;
        }
        if (r >= 6000 && r < 7000)
        {
            const int sec = self.engine.playBlocks()[(size_t) k].section;
            if (r == 6000) self.askLength (sec);
            else if (self.engine.songForEditing().setSectionLength (sec, r - 6000)) self.structureEdited();
            return;
        }
        if (r == 2 && self.engine.getSong().isEmpty())
        {
            // empty song: the part goes away (from the timeline too) unless the arrangement plays it again
            const int sec = self.engine.playBlocks()[(size_t) k].section;
            const int id = sections[(size_t) sec].id;
            if (self.engine.getSong().activeArrangement < 0) // file order: the part itself goes
            {
                if (self.engine.songForEditing().deleteSectionRipple (sec))
                    self.structureEdited();
                return;
            }
            self.editBlocks ([k, cur] (std::vector<int>& b) { b.erase (b.begin() + k); return k < cur ? -1 : 0; });
            auto& song = self.engine.songForEditing();
            bool used = false;
            for (const auto& a : song.arrangements)
                used |= std::find (a.blocks.begin(), a.blocks.end(), id) != a.blocks.end();
            const int idx = song.sectionIndexById (id);
            if (! used && idx >= 0 && song.deleteSectionRipple (idx))
                self.structureEdited();
            return;
        }
        if (r == 1)
            self.editBlocks ([k, cur] (std::vector<int>& b) { b.insert (b.begin() + k + 1, b[(size_t) k]); return k + 1 <= cur ? 1 : 0; });
        else if (r == 2)
            self.editBlocks ([k, cur] (std::vector<int>& b) { b.erase (b.begin() + k); return k < cur ? -1 : 0; });
        else if (r == 3)
            self.editBlocks ([k] (std::vector<int>& b) { std::swap (b[(size_t) k], b[(size_t) k - 1]); return 0; });
        else if (r == 4 && k + 1 < (int) self.engine.playBlocks().size())
            self.editBlocks ([k] (std::vector<int>& b) { std::swap (b[(size_t) k], b[(size_t) k + 1]); return 0; });
        else if (r >= 3000 && r < 4000)
        {
            const int part = r - 3000;
            self.editBlocks ([&self, k, cur, part] (std::vector<int>& b) { b.insert (b.begin() + k + 1, self.appendNewSection (part)); return k + 1 <= cur ? 1 : 0; });
        }
        else if (r >= 4000 && r < 5000)
        {
            const int part = r - 4000;
            self.editBlocks ([&self, k, cur, part] (std::vector<int>& b) { b.insert (b.begin() + k, self.appendNewSection (part)); return k <= cur ? 1 : 0; });
        }
        else if (r >= 1000 && r < 2000)
        {
            const int id = idOf (r - 1000);
            self.editBlocks ([k, cur, id] (std::vector<int>& b) { b.insert (b.begin() + k + 1, id); return k + 1 <= cur ? 1 : 0; });
        }
        else if (r >= 2000)
        {
            const int id = idOf (r - 2000);
            self.editBlocks ([k, cur, id] (std::vector<int>& b) { b.insert (b.begin() + k, id); return k <= cur ? 1 : 0; });
        }
    });
}

void SectionBar::askArrangementName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done)
{
    auto* w = new ui::Dialog (title, {}, this);
    w->addTextEditor ("name", initial);
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Annulla", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, done] (int r)
    {
        const auto name = w->getTextEditorContents ("name").trim();
        if (r == 1 && name.isNotEmpty()) done (name);
    }), true);
}

void SectionBar::showArrangementMenu()
{
    const auto& song = engine.getSong();
    juce::PopupMenu m;
    m.addSectionHeader ("Arrangiamento");
    m.addItem (1, "Originale", true, song.activeArrangement < 0);
    for (size_t i = 0; i < song.arrangements.size(); ++i)
        m.addItem (100 + (int) i, juce::String (song.arrangements[i].name), true, song.activeArrangement == (int) i);
    m.addSeparator();
    m.addItem (2, "Nuovo da questo...");
    m.addItem (3, "Rinomina...", song.activeArrangement >= 0);
    m.addItem (4, "Elimina", song.activeArrangement >= 0);

    juce::Component::SafePointer<SectionBar> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (arrangementButton), [safe] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        auto& s = self.engine.songForEditing();
        auto changed = [safe]
        {
            safe->engine.arrangementChanged (0);
            safe->scrollX = 0;
            safe->lastKey = {};
            safe->clampScroll();
            safe->repaint();
            if (safe->onArrangementEdited) safe->onArrangementEdited();
        };
        if (r == 1) { s.activeArrangement = -1; changed(); }
        else if (r >= 100) { if ((size_t) (r - 100) < s.arrangements.size()) { s.activeArrangement = r - 100; changed(); } }
        else if (r == 2)
            self.askArrangementName ("Nuovo arrangiamento", "Arrangiamento " + juce::String ((int) s.arrangements.size() + 1),
                                     [safe, changed] (juce::String name)
            {
                if (safe == nullptr) return;
                safe->engine.songForEditing().newArrangementFromCurrent (name.toStdString());
                changed();
            });
        else if (r == 3 && s.activeArrangement >= 0)
            self.askArrangementName ("Rinomina arrangiamento", juce::String (s.arrangements[(size_t) s.activeArrangement].name),
                                     [safe, changed] (juce::String name)
            {
                if (safe == nullptr) return;
                auto& song = safe->engine.songForEditing();
                if (song.activeArrangement >= 0) song.arrangements[(size_t) song.activeArrangement].name = name.toStdString();
                changed();
            });
        else if (r == 4 && s.activeArrangement >= 0)
        {
            s.arrangements.erase (s.arrangements.begin() + s.activeArrangement);
            s.activeArrangement = -1;
            changed();
        }
    });
}

// ---------------------------------------------------------------------------------------------
// Mouse
// ---------------------------------------------------------------------------------------------

void SectionBar::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    dropAt = -1;
    dragFrom = chipIndexAt (e.x);
    const int n = (int) engine.playBlocks().size();
    if (dragFrom < 0)
        return;

    if (dragFrom == n) // "+": append a block
    {
        dragFrom = -1;
        if (engine.getSong().sections.empty()) return;
        juce::PopupMenu m;
        m.addSectionHeader ("Aggiungi in fondo");
        if (engine.getSong().isEmpty())
        {
            juce::PopupMenu fresh;
            addNewPartMenu (fresh, 3000);
            m.addSubMenu ("Parte nuova", fresh);
            m.addSeparator();
            m.addSectionHeader ("Ripeti una parte");
        }
        addSectionMenu (m, 1000);
        juce::Component::SafePointer<SectionBar> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options(), [safe] (int r)
        {
            if (safe == nullptr || r < 1000) return;
            if (r >= 3000)
            {
                const int part = r - 3000;
                auto* self = safe.getComponent();
                safe->editBlocks ([self, part] (std::vector<int>& b) { b.push_back (self->appendNewSection (part)); return 0; });
                return;
            }
            if ((size_t) (r - 1000) >= safe->engine.getSong().sections.size()) return;
            const int id = safe->engine.getSong().sections[(size_t) (r - 1000)].id;
            safe->editBlocks ([id] (std::vector<int>& b) { b.push_back (id); return 0; });
        });
        return;
    }
    if (e.mods.isPopupMenu())
    {
        if (editMode) showBlockMenu (dragFrom);
        dragFrom = -1;
        return;
    }
    if (loopIconBounds (dragFrom).expanded (6.0f, 6.0f).contains (e.position))
    {
        engine.toggleBlockLoop (dragFrom);
        dragFrom = -1;
        lastKey = {};
        repaint();
    }
}

void SectionBar::mouseDrag (const juce::MouseEvent& e)
{
    if (dragFrom < 0)
        return;
    if (editMode && ! dragging && e.getDistanceFromDragStart() > 8)
        dragging = true;
    if (dragging)
    {
        const int n = (int) engine.playBlocks().size();
        const float local = (float) (e.x - (cardW + 12)) + scrollX;
        dropAt = juce::jlimit (0, n, (int) std::floor ((local + (float) (chipW + gap) * 0.5f) / (float) (chipW + gap)));
        repaint();
    }
}

void SectionBar::mouseUp (const juce::MouseEvent& e)
{
    const int from = dragFrom;
    dragFrom = -1;
    if (from < 0)
        return;

    if (dragging)
    {
        dragging = false;
        const int to = dropAt > from ? dropAt - 1 : dropAt;
        dropAt = -1;
        if (to >= 0 && to != from)
        {
            const int cur = engine.currentBlock();
            editBlocks ([from, to, cur] (std::vector<int>& b)
            {
                const int id = b[(size_t) from];
                b.erase (b.begin() + from);
                b.insert (b.begin() + to, id);
                if (from == cur) return to - cur;
                int shift = 0;
                if (from < cur && to >= cur) shift = -1;
                if (from > cur && to <= cur) shift = 1;
                return shift;
            });
        }
        repaint();
        return;
    }

    if (chipIndexAt (e.x) == from && onBlockClicked)
        onBlockClicked (from);
}

void SectionBar::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
    scrollX -= d * 600.0f;
    clampScroll();
    repaint();
}
