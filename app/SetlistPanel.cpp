#include "SetlistPanel.h"
#include "SongInfo.h"
#include "Keys.h"
#include <cmath>

namespace
{
juce::String lengthText (double seconds)
{
    if (seconds <= 0.0) return {};
    const int s = (int) std::round (seconds);
    if (s >= 3600) return juce::String (s / 3600) + ":" + juce::String (s / 60 % 60).paddedLeft ('0', 2) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
    return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
}

// 82.0021 is 82: JUCE writes every decimal when it is asked for none
juce::String bpmText (double bpm)
{
    return std::abs (bpm - std::round (bpm)) < 0.005 ? juce::String (juce::roundToInt (bpm)) : juce::String (bpm, 1);
}

juce::String songDetails (const pbc::Song& s)
{
    juce::StringArray parts;
    if (s.isEmpty() && ! s.key.empty()) parts.add (juce::String (s.key)); // (the others have it on the right)
    parts.add (bpmText (s.tempo.initialBpm()) + " BPM");
    if (s.activeArrangement >= 0 && (size_t) s.activeArrangement < s.arrangements.size())
        parts.add (juce::String (s.arrangements[(size_t) s.activeArrangement].name));
    if (s.isEmpty()) parts.add (s.generatedGuide && ! s.sections.empty() ? "click + guida" : "click + pad");
    else if (s.playingSeconds() > 0.0) parts.add (lengthText (s.playingSeconds()));
    return parts.joinIntoString ("  \xc2\xb7  ");
}
juce::String libraryDetails (const pbc::Song& s)
{
    juce::StringArray parts;
    if (s.isEmpty() && ! s.key.empty()) parts.add (juce::String (s.key));
    parts.add (bpmText (s.tempo.initialBpm()) + " BPM");
    if (s.lengthSeconds > 0.0) parts.add (lengthText (s.lengthSeconds));
    return parts.joinIntoString ("  \xc2\xb7  ");
}

// "Bb", "A#", "Sib minore", "F#m": 0-11 from C, +12 for the minor ones; -1 = not a key
int keyNumber (const juce::String& text)
{
    const auto k = text.trim();
    if (k.isEmpty()) return -1;
    static const char* const italian[] = { "do", "re", "mi", "fa", "sol", "la", "si" };
    static const int notes[] = { 0, 2, 4, 5, 7, 9, 11 };
    int n = -1, used = 0;
    for (int i = 0; i < 7 && n < 0; ++i)
        if (k.startsWithIgnoreCase (italian[i])) { n = notes[i]; used = juce::String (italian[i]).length(); }
    if (n < 0)
    {
        const int i = juce::String ("CDEFGAB").indexOfChar (juce::CharacterFunctions::toUpperCase (k[0]));
        if (i < 0) return -1;
        n = notes[i];
        used = 1;
    }
    auto rest = k.substring (used);
    if (rest.startsWithChar ('#')) { ++n; rest = rest.substring (1); }
    else if (rest.startsWithChar ('b')) { --n; rest = rest.substring (1); }
    rest = rest.trim();
    return (n + 12) % 12 + ((rest.startsWith ("m") && ! rest.startsWithIgnoreCase ("maj") && ! rest.startsWithIgnoreCase ("mag")) || rest.startsWith ("-") ? 12 : 0);
}

const char* const keyNames[] = { "C", "C# / Db", "D", "D# / Eb", "E", "F", "F# / Gb", "G", "G# / Ab", "A", "A# / Bb", "B" };

// The icons of the transitions (as in Playback's menu), drawn in `r` with the current colour
void drawTransitionIcon (juce::Graphics& g, juce::Rectangle<float> r, TransitionMode mode)
{
    // the setlist runs top to bottom: the icons point down (Playback's run left to right)
    const juce::Graphics::ScopedSaveState saved (g);
    g.addTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::halfPi, r.getCentreX(), r.getCentreY()));
    const auto c = r.getCentre();
    const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
    const juce::PathStrokeType stroke (juce::jmax (1.4f, s * 0.16f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    juce::Path p;
    switch (mode)
    {
        case TransitionMode::CueNext: // ->|> : an arrow into a triangle
            p.startNewSubPath (c.x - s * 0.8f, c.y); p.lineTo (c.x + s * 0.05f, c.y);
            g.strokePath (p, stroke);
            p.clear(); p.addTriangle (c.x + s * 0.05f, c.y - s * 0.45f, c.x + s * 0.05f, c.y + s * 0.45f, c.x + s * 0.8f, c.y);
            g.fillPath (p);
            break;
        case TransitionMode::Stay: // ->| : an arrow against a bar
            p.startNewSubPath (c.x - s * 0.8f, c.y); p.lineTo (c.x + s * 0.3f, c.y);
            p.startNewSubPath (c.x + s * 0.0f, c.y - s * 0.35f); p.lineTo (c.x + s * 0.35f, c.y); p.lineTo (c.x + s * 0.0f, c.y + s * 0.35f);
            p.startNewSubPath (c.x + s * 0.75f, c.y - s * 0.55f); p.lineTo (c.x + s * 0.75f, c.y + s * 0.55f);
            g.strokePath (p, stroke);
            break;
        case TransitionMode::AutoLink: // two links of a chain
            p.addRoundedRectangle (c.x - s * 0.85f, c.y - s * 0.32f, s * 1.0f, s * 0.64f, ui::corner (s * 0.32f));
            p.addRoundedRectangle (c.x - s * 0.15f, c.y - s * 0.32f, s * 1.0f, s * 0.64f, ui::corner (s * 0.32f));
            g.strokePath (p, stroke);
            break;
        case TransitionMode::Overlap: // two lines, the second starting before the first ends
            p.startNewSubPath (c.x - s * 0.8f, c.y - s * 0.4f); p.lineTo (c.x + s * 0.25f, c.y - s * 0.4f);
            p.quadraticTo (c.x + s * 0.45f, c.y - s * 0.4f, c.x + s * 0.45f, c.y - s * 0.15f);
            p.startNewSubPath (c.x - s * 0.45f, c.y + s * 0.15f);
            p.quadraticTo (c.x - s * 0.45f, c.y + s * 0.4f, c.x - s * 0.25f, c.y + s * 0.4f); p.lineTo (c.x + s * 0.8f, c.y + s * 0.4f);
            g.strokePath (p, stroke);
            break;
        case TransitionMode::Crossfade: // one level going down while the other comes up
            p.startNewSubPath (c.x - s * 0.8f, c.y - s * 0.5f);
            p.cubicTo (c.x, c.y - s * 0.5f, c.x, c.y + s * 0.5f, c.x + s * 0.8f, c.y + s * 0.5f);
            p.startNewSubPath (c.x - s * 0.8f, c.y + s * 0.5f);
            p.cubicTo (c.x, c.y + s * 0.5f, c.x, c.y - s * 0.5f, c.x + s * 0.8f, c.y - s * 0.5f);
            g.strokePath (p, stroke);
            break;
    }
}

std::unique_ptr<juce::Drawable> transitionDrawable (TransitionMode mode, juce::Colour colour)
{
    juce::Image img (juce::Image::ARGB, 40, 40, true);
    {
        juce::Graphics g (img);
        g.setColour (colour);
        drawTransitionIcon (g, { 4.0f, 4.0f, 32.0f, 32.0f }, mode);
    }
    auto d = std::make_unique<juce::DrawableImage>();
    d->setImage (img);
    return d;
}
} // namespace

// ---------------------------------------------------------------------------------------------
// The rows
// ---------------------------------------------------------------------------------------------
class SetlistPanel::List : public juce::Component
{
public:
    explicit List (SetlistPanel& p) : owner (p) {}

    static int rowHeight() { return ui::board() ? (ui::metrics.small ? 60 : 76) : 58; }

    void update()
    {
        ids = owner.visibleIds();
        setSize (getWidth(), ids.isEmpty() ? 90 : rowY (ids.size()) + (owner.showingLibrary ? 8 : totalH));
        repaint();
    }

    static constexpr int headH = 30, totalH = 44;

    // under the last song: how many they are and how long they last together
    juce::String totalText() const
    {
        double sum = 0.0;
        int songs = 0;
        for (const auto& id : ids)
            if (const auto* ls = owner.library.findSong (id)) { ++songs; sum += ls->song.playingSeconds(); }
        return juce::String (songs) + (songs == 1 ? " brano" : " brani") + (sum > 0.0 ? "    " + lengthText (sum) : juce::String());
    }
    bool isHead (int i) const { return i >= 0 && i < ids.size() && ids[i].startsWithChar ('#'); }
    int rowY (int row) const
    {
        int y = 0;
        for (int i = 0; i < row; ++i) y += isHead (i) ? headH : rowHeight();
        return y;
    }

    void paint (juce::Graphics& g) override
    {
        const bool inSetlist = ! owner.showingLibrary;
        int y = 0;
        for (int i = 0; i < ids.size(); ++i)
        {
            const int top0 = y;
            y += isHead (i) ? headH : rowHeight();
            if (y < g.getClipBounds().getY() || top0 > g.getClipBounds().getBottom()) continue;
            if (isHead (i)) // an author, an album, a tempo, a key
            {
                auto h = juce::Rectangle<int> (0, top0, getWidth(), headH).reduced (12, 0).withTrimmedTop (6);
                const auto name = ids[i].substring (1);
                const bool closed = owner.isClosed (name);
                const auto c = h.removeFromLeft (14).toFloat().getCentre();
                juce::Path t;
                if (closed) t.addTriangle (c.x - 3.0f, c.y - 4.0f, c.x - 3.0f, c.y + 4.0f, c.x + 3.0f, c.y);
                else t.addTriangle (c.x - 4.0f, c.y - 3.0f, c.x + 4.0f, c.y - 3.0f, c.x, c.y + 3.0f);
                g.setColour (i == hoverRow ? ui::col::text : ui::col::textDim);
                g.fillPath (t);
                g.setFont (ui::heavy (13.5f));
                g.drawText (name, h.withTrimmedLeft (4), juce::Justification::centredLeft, true);
                continue;
            }
            const auto* ls = owner.library.findSong (ids[i]);
            if (ls == nullptr) continue;
            if (ui::board()) { paintBoardRow (g, i, top0, *ls); continue; }
            auto r = juce::Rectangle<int> (0, top0, getWidth(), rowHeight()).reduced (8, 3);
            const bool current = ids[i] == owner.currentId;
            const bool queued = ids[i] == owner.queuedId;
            const bool dragged = i == dragRow && dragging;

            g.setColour (current ? ui::col::accent.withAlpha (0.13f) : (i == hoverRow ? ui::col::panelHi : ui::col::panel));
            g.fillRoundedRectangle (r.toFloat(), ui::corner (6.0f));
            if (current)
            {
                g.setColour (ui::col::accent);
                g.fillRoundedRectangle (r.removeFromLeft (4).toFloat(), ui::corner (2.0f));
            }
            else
                r.removeFromLeft (4);
            if (dragged)
            {
                g.setColour (ui::col::accent.withAlpha (0.6f));
                g.drawRoundedRectangle (r.toFloat(), ui::corner (6.0f), 1.0f);
            }

            r.removeFromLeft (6);
            if (inSetlist)
            {
                g.setColour (current ? ui::col::accent : ui::col::textFaint);
                g.setFont (ui::mono (15.0f));
                g.drawText (juce::String (i + 1), r.removeFromLeft (26), juce::Justification::centredLeft);
            }

            if (const auto image = songinfo::cover (owner.library, ls->song.cover); image.isValid())
            {
                const auto square = r.removeFromLeft (r.getHeight()).toFloat().reduced (4.0f);
                r.removeFromLeft (6);
                juce::Path p;
                p.addRoundedRectangle (square, ui::corner (5.0f));
                const juce::Graphics::ScopedSaveState saved (g);
                g.reduceClipRegion (p);
                g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
                g.setOpacity (1.0f);
                g.drawImage (image, square, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
            }

            auto right = r.removeFromRight (inSetlist ? 6 : 34);
            if (! inSetlist)
            {
                const bool inList = owner.library.findSetlist (owner.setlistId) != nullptr
                                 && owner.library.findSetlist (owner.setlistId)->songIds.contains (ids[i]);
                g.setColour (inList ? ui::col::accent : ui::col::textDim);
                g.setFont (ui::heavy (19.0f));
                g.drawText (inList ? juce::String (juce::CharPointer_UTF8 ("\xe2\x9c\x93")) : juce::String ("+"),
                            right.withTrimmedRight (6), juce::Justification::centred);
            }

            if (! ls->song.isEmpty()) // its key: press it to change it
            {
                const auto k = owner.keyShown (ids[i], ls->song);
                const auto pill = keyButton (i).toFloat();
                r.setRight ((int) pill.getX() - 6);
                g.setColour (i == hoverRow && hoverKey ? ui::col::raised.brighter (0.1f) : ui::col::raised);
                g.fillRoundedRectangle (pill, ui::corner (6.0f));
                g.setColour (! k.ready ? ui::col::warn : k.original ? ui::col::text : ui::col::accent);
                g.setFont (ui::font (k.text.length() > 3 ? 11.5f : 13.5f, true));
                g.drawText (k.text, pill, juce::Justification::centred, false);
            }

            auto top = r.removeFromTop (r.getHeight() / 2 + 4);
            if (queued)
            {
                auto badge = top.removeFromRight (62).reduced (0, 7);
                g.setColour (ui::col::warn);
                g.fillRoundedRectangle (badge.toFloat(), ui::corner (3.0f));
                g.setColour (ui::col::bg);
                g.setFont (ui::font (10.5f, true));
                g.drawText ("Prossima", badge, juce::Justification::centred);
            }
            g.setColour (current ? ui::col::text : ui::col::text.withAlpha (0.9f));
            g.setFont (ui::heavy (15.5f));
            g.drawFittedText (juce::String (ls->song.title), top.withTrimmedBottom (1), juce::Justification::bottomLeft, 1, 0.8f);

            g.setColour (ui::col::textDim);
            g.setFont (ui::font (12.5f));
            g.drawText (inSetlist ? songDetails (ls->song) : libraryDetails (ls->song), r.withTrimmedTop (1), juce::Justification::topLeft, true);
        }

        if (! owner.showingLibrary && ! ids.isEmpty())
        {
            g.setColour (ui::col::textDim);
            g.setFont (ui::board() ? ui::px (14.0f, 700) : ui::font (12.5f, true));
            const int x = ui::board() ? 46 : 18;
            g.drawText (totalText(), x, y + 12, getWidth() - x - 20, 20, juce::Justification::centredLeft, true);
        }

        if (ids.isEmpty())
        {
            g.setColour (ui::col::textFaint);
            g.setFont (ui::font (13.0f));
            g.drawFittedText (owner.showingLibrary ? "Nessuna canzone.\nTrascina qui una cartella di tracce."
                                                   : owner.library.setlists().empty() ? "Nessuna scaletta.\nCreane una dal menu in alto."
                                                                                       : "Scaletta vuota.\nAggiungi canzoni dalla Libreria.",
                              getLocalBounds().reduced (20, 16).withHeight (60), juce::Justification::centredTop, 3);
        }

        if (dragging && dropRow >= 0)
        {
            g.setColour (ui::col::accent);
            g.fillRect (10, dropRow * rowHeight() - 1, getWidth() - 20, 2);
        }

        // between two songs of the setlist: what happens when the first one ends
        if (! owner.showingLibrary)
            if (auto* sl = owner.library.findSetlist (owner.setlistId))
                for (int i = 0; i + 1 < ids.size(); ++i)
                {
                    const auto tr = sl->transitionAfter (ids[i]);
                    const auto b = transitionButton (i).toFloat();
                    const bool special = tr.mode != TransitionMode::CueNext;
                    const bool hot = i == hoverTransition;
                    if (ui::board())
                    {
                        g.setColour (hot ? ui::col::raised : ui::col::panelHi);
                        g.fillEllipse (b);
                        g.setColour (special ? ui::col::accent : ui::col::line);
                        g.drawEllipse (b.reduced (1.0f), 2.0f);
                    }
                    else
                    {
                        g.setColour (special ? ui::col::accent.withAlpha (0.25f).overlaidWith (ui::col::panelHi) : ui::col::panelHi);
                        g.fillEllipse (b);
                        g.setColour (special ? ui::col::accent : ui::col::line.brighter (0.3f));
                        g.drawEllipse (b.reduced (0.5f), 1.0f);
                    }
                    g.setColour (special ? ui::col::accent : ui::col::text);
                    drawTransitionIcon (g, b.reduced (ui::board() ? 6.0f : 5.0f), tr.mode);
                    if (! tr.continuePad) // the pad stops here: a small mark
                    {
                        g.setColour (ui::col::warn);
                        g.fillEllipse (b.getRight() - 6.0f, b.getY() - 1.0f, 6.0f, 6.0f);
                    }
                }
    }

    // The board: no boxes. On the left a dot by the song that is loaded and, between two songs, how one goes into the other
    // (a click changes it); the title, and under it key
    // (a click changes it), tempo and length
    void paintBoardRow (juce::Graphics& g, int i, int y, const LibrarySong& ls)
    {
        const bool inSetlist = ! owner.showingLibrary, current = ids[i] == owner.currentId, queued = ids[i] == owner.queuedId;
        const bool small = ui::metrics.small;
        const int h = rowHeight(), titleY = y + (small ? 8 : 16), subY = titleY + (small ? 25 : 29);
        if (i == hoverRow || (i == dragRow && dragging))
        {
            g.setColour (ui::col::text.withAlpha (i == dragRow && dragging ? 0.12f : 0.05f));
            g.fillRoundedRectangle (juce::Rectangle<int> (12, y + 4, getWidth() - 24, h - 8).toFloat(), 14.0f);
        }
        if (current)
        {
            g.setColour (ui::col::accent);
            g.fillEllipse (24.0f, (float) titleY + 9.0f, 10.0f, 10.0f);
        }
        int right = getWidth() - 20;
        if (! inSetlist)
        {
            const auto* sl = owner.library.findSetlist (owner.setlistId);
            const bool inList = sl != nullptr && sl->songIds.contains (ids[i]);
            const auto c = juce::Rectangle<float> ((float) getWidth() - 46.0f, (float) y, 30.0f, (float) h).getCentre();
            juce::Path p;
            if (inList) { p.startNewSubPath (c.x - 6.0f, c.y); p.lineTo (c.x - 2.0f, c.y + 4.5f); p.lineTo (c.x + 6.0f, c.y - 5.0f); }
            else { p.startNewSubPath (c.x - 6.0f, c.y); p.lineTo (c.x + 6.0f, c.y); p.startNewSubPath (c.x, c.y - 6.0f); p.lineTo (c.x, c.y + 6.0f); }
            g.setColour (inList ? ui::col::accent : ui::col::textDim);
            g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            right = getWidth() - 50;
        }
        if (const auto image = songinfo::cover (owner.library, ls.song.cover); image.isValid())
        {
            const float side = small ? 38.0f : 44.0f;
            const auto square = juce::Rectangle<float> ((float) right - side, (float) y + ((float) h - side) * 0.5f, side, side);
            right -= (int) side + 8;
            juce::Path p;
            p.addRoundedRectangle (square, 8.0f);
            const juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (p);
            g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
            g.setOpacity (1.0f);
            g.drawImage (image, square, juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
        }
        g.setColour (current ? ui::col::text : i == hoverRow ? ui::col::text.withAlpha (0.85f) : ui::col::textDim);
        ui::drawShrunk (g, juce::String (ls.song.title), juce::Rectangle<int> (46, titleY, right - 46, 27).toFloat(), small ? 17.0f : 20.0f, current ? 700 : 500, juce::Justification::centredLeft, 12.0f);

        g.setFont (ui::px (14.0f, 500));
        const auto key = keyButton (i);
        int x = 46;
        if (! ls.song.isEmpty() || ! ls.song.key.empty())
        {
            const auto k = owner.keyShown (ids[i], ls.song);
            g.setColour (! k.ready ? ui::col::warn : ! k.original ? ui::col::accent : i == hoverRow && hoverKey ? ui::col::text : ui::col::textDim);
            g.drawText (k.text, x, subY, key.getWidth(), 19, juce::Justification::centredLeft, false);
            if (i == hoverRow && hoverKey)
                g.fillRect ((float) x, (float) subY + 19.0f, juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), k.text), 1.0f);
            x += juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), k.text)) + 12;
        }
        g.setColour (queued ? ui::col::warn : ui::col::textDim);
        juce::String rest = bpmText (ls.song.tempo.initialBpm());
        if (ls.song.isEmpty()) rest << "    " << (ls.song.generatedGuide && ! ls.song.sections.empty() ? "click + guida" : "click + pad");
        else if (const double t = inSetlist ? ls.song.playingSeconds() : ls.song.lengthSeconds; t > 0.0) rest << "    " << lengthText (t);
        if (queued) rest << "    Prossima";
        else if (inSetlist && ls.song.activeArrangement >= 0 && (size_t) ls.song.activeArrangement < ls.song.arrangements.size())
            rest << "    " << juce::String (ls.song.arrangements[(size_t) ls.song.activeArrangement].name);
        g.drawText (rest, x, subY, juce::jmin (right, getWidth() - 46) - x, 19, juce::Justification::centredLeft, true);
    }

    juce::Rectangle<int> keyButton (int row) const
    {
        if (ui::board()) return { 42, rowY (row) + (ui::metrics.small ? 30 : 41), 40, 26 };
        const int right = getWidth() - 8 - (owner.showingLibrary ? 36 : 8);
        return { right - 42, rowY (row) + (rowHeight() - 28) / 2, 42, 28 };
    }
    bool overKey (int row, juce::Point<int> p) const
    {
        if (row < 0 || row >= ids.size() || isHead (row) || ! keyButton (row).expanded (3).contains (p)) return false;
        const auto* ls = owner.library.findSong (ids[row]);
        return ls != nullptr && ! ls->song.isEmpty();
    }

    juce::Rectangle<int> transitionButton (int row) const
    {
        if (ui::board()) // the column of the dot, clear of the dot itself
        {
            const int d = ui::metrics.small ? 26 : 32;
            return { 29 - d / 2, (row + 1) * rowHeight() - (ui::metrics.small ? 16 : 14), d, d };
        }
        return { getWidth() - 40, (row + 1) * rowHeight() - 12, 24, 24 };
    }

    int rowAt (int y) const
    {
        for (int i = 0, at = 0; i < ids.size() && y >= at; ++i)
        {
            at += isHead (i) ? headH : rowHeight();
            if (y < at) return i;
        }
        return -1;
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        const int row = rowAt (e.y);
        const bool key = overKey (row, e.getPosition());
        int over = -1;
        if (ui::board() && ! owner.showingLibrary)
            for (int i = 0; i + 1 < ids.size(); ++i)
                if (transitionButton (i).expanded (3).contains (e.getPosition())) over = i;
        if (over != hoverTransition) { hoverTransition = over; repaint(); }
        if (key != hoverKey) { hoverKey = key; repaint(); }
        setHover (row);
    }
    void mouseExit (const juce::MouseEvent&) override { hoverKey = false; if (hoverTransition >= 0) { hoverTransition = -1; repaint(); } setHover (-1); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! owner.showingLibrary)
            for (int i = 0; i + 1 < ids.size(); ++i)
                if (transitionButton (i).expanded (3).contains (e.getPosition()))
                {
                    dragRow = -1;
                    owner.showTransitionMenu (ids[i], localAreaToGlobal (transitionButton (i)));
                    return;
                }
        dragRow = rowAt (e.y);
        dragging = false;
        if (isHead (dragRow))
        {
            owner.fold (ids[dragRow].substring (1));
            dragRow = -1;
            return;
        }
        if (dragRow < 0) return;
        if (! e.mods.isPopupMenu() && overKey (dragRow, e.getPosition()))
        {
            if (owner.onKeyMenu) owner.onKeyMenu (ids[dragRow], localAreaToGlobal (keyButton (dragRow)));
            dragRow = -1;
            return;
        }
        if (e.mods.isPopupMenu())
        {
            owner.showSongMenu (ids[dragRow], ! owner.showingLibrary, dragRow);
            dragRow = -1;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragRow < 0 || owner.showingLibrary) return;
        if (! dragging && e.getDistanceFromDragStart() > 6) dragging = true;
        if (dragging)
        {
            dropRow = juce::jlimit (0, ids.size(), (e.y + rowHeight() / 2) / rowHeight());
            repaint();
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragRow < 0 && ! dragging) return;
        const int row = dragRow;
        dragRow = -1;
        if (row < 0) return;

        if (dragging)
        {
            dragging = false;
            if (auto* sl = owner.library.findSetlist (owner.setlistId))
            {
                int to = dropRow > row ? dropRow - 1 : dropRow;
                if (to != row && to >= 0)
                {
                    sl->songIds.move (row, to);
                    owner.library.saveSetlist (*sl);
                }
            }
            dropRow = -1;
            update();
            return;
        }

        if (owner.showingLibrary && e.x > getWidth() - 46)
        {
            owner.addToSetlist (ids[row]);
            return;
        }
        if (owner.onSongChosen) owner.onSongChosen (ids[row]);
    }

    juce::StringArray ids;

private:
    void setHover (int r) { if (r != hoverRow) { hoverRow = r; repaint(); } }
    SetlistPanel& owner;
    bool hoverKey = false;
    int hoverTransition = -1;
    int hoverRow = -1, dragRow = -1, dropRow = -1;
    bool dragging = false;
};

// ---------------------------------------------------------------------------------------------

SetlistPanel::SetlistPanel (Library& lib) : library (lib)
{
    list = std::make_unique<List> (*this);
    viewport.setViewedComponent (list.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);

    for (auto* c : std::initializer_list<juce::Component*> { &setlistBox, &setlistMenuButton, &setlistTab, &libraryTab,
                                                            &importButton, &emptyButton, &search, &sortBox, &viewport })
        addAndMakeVisible (c);
    addChildComponent (switchButton);
    switchButton.setOutlined (true);
    switchButton.onClick = [this] { (showingLibrary ? setlistTab : libraryTab).onClick(); };

    lookAndFeelChanged();
    setlistBox.onChange = [this]
    {
        const int i = setlistBox.getSelectedId() - 1;
        if (i >= 0 && i < (int) library.setlists().size())
        {
            setlistId = library.setlists()[(size_t) i].id;
            list->update();
            if (onSetlistSwitched) onSetlistSwitched();
        }
    };
    setlistMenuButton.onClick = [this] { showSetlistMenu(); };

    for (auto* t : { &setlistTab, &libraryTab })
    {
        t->setToggleable (true);
        t->setFontSize (12.0f);
    }
    setlistTab.setBare (true);
    libraryTab.setBare (true);
    setlistTab.setOn (true);
    setlistTab.onClick = [this] { showingLibrary = false; setlistTab.setOn (true); libraryTab.setOn (false); resized(); list->update(); };
    libraryTab.onClick = [this] { showingLibrary = true; setlistTab.setOn (false); libraryTab.setOn (true); resized(); list->update(); };

    importButton.setFontSize (12.0f);
    emptyButton.setFontSize (12.0f);
    importButton.onClick = [this] { if (onImportMultitrack) onImportMultitrack(); };
    emptyButton.onClick = [this] { if (onNewEmptySong) onNewEmptySong(); };

    search.setIndents (9, 0);
    search.setJustification (juce::Justification::centredLeft); // in the middle of its field
    sortBox.addItemList ({ "Titolo", "Autore", "Album", "BPM", "Tonalita'" }, 1);
    sortBox.setSelectedId (1, juce::dontSendNotification);
    sortBox.setTooltip ("Come dividere la libreria");
    sortBox.onChange = [this]
    {
        viewport.setViewPosition (0, 0);
        list->update();
        if (onSortChanged) onSortChanged();
    };
    search.onTextChange = [this] { list->update(); };
    // (the library is not read yet: refresh() comes after it)
}

SetlistPanel::~SetlistPanel() = default;

void SetlistPanel::refresh()
{
    // No setlist is made here: a new installation has none, and one appears only when you ask for it.
    if (library.findSetlist (setlistId) == nullptr)
        setlistId = library.setlists().empty() ? juce::String() : library.setlists().front().id;

    setlistBox.clear (juce::dontSendNotification);
    for (size_t i = 0; i < library.setlists().size(); ++i)
    {
        const auto& sl = library.setlists()[i];
        juce::PopupMenu::Item item (sl.name);
        item.itemID = (int) i + 1;
        item.shortcutKeyDescription = juce::String (sl.songIds.size()); // how many songs, on the right
        setlistBox.getRootMenu()->addItem (std::move (item));
        if (sl.id == setlistId)
            setlistBox.setSelectedId ((int) i + 1, juce::dontSendNotification);
    }
    setlistBox.setTextWhenNothingSelected ("Nessuna scaletta");
    setlistBox.setEnabled (! library.setlists().empty());
    if (library.setlists().empty() && ! showingLibrary)
        libraryTab.onClick(); // the songs are there
    list->update();
}

void SetlistPanel::selectSetlist (const juce::String& id)
{
    if (library.findSetlist (id) != nullptr)
        setlistId = id;
    refresh();
}

void SetlistPanel::setCurrent (const juce::String& songId, const juce::String& queued)
{
    if (songId == currentId && queued == queuedId) return;
    currentId = songId;
    queuedId = queued;
    list->repaint();
}

SetlistPanel::KeyShown SetlistPanel::keyShown (const juce::String& songId, const pbc::Song& s) const
{
    KeyShown k;
    int v = s.activeVersion;
    juce::String name (s.currentKey());
    if (const auto* sl = const_cast<Library&> (library).findSetlist (setlistId); sl != nullptr && ! showingLibrary)
        if (const auto code = sl->keyOf (songId); code.isNotEmpty())
        {
            v = pbc::versionForCode (s, code.toStdString());
            name = juce::String (pbc::keyNameForCode (s, code.toStdString()));
        }
    k.original = v == -1;
    k.ready = v != -2;
    k.text = songId == preparingId ? juce::String (preparingPercent) + "%" : name.isEmpty() ? juce::String ("Tono") : name + (k.ready ? "" : "!");
    if (songId == preparingId) k.ready = false;
    return k;
}

void SetlistPanel::setPreparing (const juce::String& songId, int percent)
{
    if (songId == preparingId && percent == preparingPercent) return;
    preparingId = songId;
    preparingPercent = percent;
    list->repaint();
}

void SetlistPanel::setSort (int s)
{
    sortBox.setSelectedId (juce::jlimit (0, 4, s) + 1, juce::dontSendNotification);
    list->update();
}

bool SetlistPanel::isClosed (const juce::String& group) const { return search.isEmpty() && closedGroups.contains (juce::String (sort()) + "|" + group); }

void SetlistPanel::fold (const juce::String& group)
{
    const auto k = juce::String (sort()) + "|" + group;
    if (closedGroups.contains (k)) closedGroups.removeString (k); else closedGroups.add (k);
    list->update();
}

juce::String SetlistPanel::groupOf (const pbc::Song& s) const
{
    switch (sort())
    {
        case 1: return s.artist.empty() ? juce::String ("Senza autore") : juce::String (s.artist);
        case 2: return s.album.empty() ? juce::String ("Senza album") : juce::String (s.album);
        case 3: { const int t = (int) std::floor (s.tempo.initialBpm() / 10.0 + 1.0e-6) * 10; return juce::String (t) + " - " + juce::String (t + 9) + " BPM"; }
        case 4: { const int k = keyNumber (juce::String (s.key)); return k < 0 ? juce::String ("Senza tonalita'") : juce::String (keyNames[k % 12]) + (k >= 12 ? " minore" : ""); }
        default: return {};
    }
}

juce::StringArray SetlistPanel::visibleIds() const
{
    juce::StringArray ids;
    if (! showingLibrary)
    {
        if (auto* sl = const_cast<Library&> (library).findSetlist (setlistId))
            ids = sl->songIds;
        return ids;
    }
    const auto filter = search.getText().trim();
    std::vector<const LibrarySong*> found;
    for (const auto& s : library.songs())
        if (filter.isEmpty() || (juce::String (s.song.title) + "\n" + juce::String (s.song.artist) + "\n" + juce::String (s.song.album)).containsIgnoreCase (filter))
            found.push_back (&s);

    const int by = sort();
    std::stable_sort (found.begin(), found.end(), [this, by] (const LibrarySong* a, const LibrarySong* b)
    {
        auto last = [by] (const pbc::Song& s) { return (by == 1 && s.artist.empty()) || (by == 2 && s.album.empty()) || (by == 4 && keyNumber (juce::String (s.key)) < 0); };
        if (last (a->song) != last (b->song)) return last (b->song); // "Senza ..." at the bottom
        int c = 0;
        if (by == 1 || by == 2) c = groupOf (a->song).compareNatural (groupOf (b->song));
        else if (by == 3)
        {
            const double x = a->song.tempo.initialBpm(), y = b->song.tempo.initialBpm();
            c = x < y - 0.005 ? -1 : x > y + 0.005 ? 1 : 0;
        }
        else if (by == 4) c = keyNumber (juce::String (a->song.key)) - keyNumber (juce::String (b->song.key));
        if (c != 0) return c < 0;
        return juce::String (a->song.title).compareNatural (juce::String (b->song.title)) < 0;
    });
    juce::String group;
    for (const auto* s : found)
    {
        const auto g = groupOf (s->song);
        if (by > 0 && ! g.equalsIgnoreCase (group))
        {
            group = g;
            ids.add ("#" + g);
        }
        if (by == 0 || ! isClosed (group)) ids.add (s->id);
    }
    return ids;
}

void SetlistPanel::showTransitionMenu (const juce::String& songId, juce::Rectangle<int> screenArea)
{
    auto* sl = library.findSetlist (setlistId);
    if (sl == nullptr) return;
    const auto tr = sl->transitionAfter (songId);
    juce::PopupMenu m;
    const auto* ls = library.findSong (songId);
    m.addSectionHeader ("Alla fine di " + (ls != nullptr ? juce::String (ls->song.title).substring (0, 22) : juce::String()));
    for (auto mode : { TransitionMode::CueNext, TransitionMode::Stay })
        m.addItem ((int) mode + 1, transitionName (mode), true, tr.mode == mode, transitionDrawable (mode, ui::col::text));
    m.addSeparator();
    m.addItem (50, "Continua pad", true, tr.continuePad);
    m.addSeparator();
    for (auto mode : { TransitionMode::AutoLink, TransitionMode::Overlap, TransitionMode::Crossfade })
        m.addItem ((int) mode + 1, transitionName (mode), true, tr.mode == mode, transitionDrawable (mode, ui::col::text));
    m.addSeparator();
    m.addItem (97, "AutoLink: subito dopo", false, false);
    m.addItem (98, "Sovrapponi: all'ultima parte", false, false);
    m.addItem (99, "Dissolvenza: 4 battute", false, false);

    juce::Component::SafePointer<SetlistPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (screenArea), [safe, songId] (int r)
    {
        if (safe == nullptr || r <= 0 || r >= 97) return;
        auto* list = safe->library.findSetlist (safe->setlistId);
        if (list == nullptr) return;
        auto t = list->transitionAfter (songId);
        if (r == 50) t.continuePad = ! t.continuePad;
        else t.mode = (TransitionMode) (r - 1);
        list->transitions[songId] = t;
        safe->library.saveSetlist (*list);
        safe->list->repaint();
    });
}

juce::String SetlistPanel::nextSongInSetlist (const juce::String& fromSongId, int direction) const
{
    auto* sl = const_cast<Library&> (library).findSetlist (setlistId);
    if (sl == nullptr || sl->songIds.isEmpty()) return {};
    const int i = sl->songIds.indexOf (fromSongId);
    const int j = i < 0 ? 0 : i + direction;
    return j >= 0 && j < sl->songIds.size() ? sl->songIds[j] : juce::String();
}

void SetlistPanel::addToSetlist (const juce::String& songId)
{
    if (auto* sl = library.findSetlist (setlistId))
    {
        if (sl->songIds.contains (songId))
        {
            sl->songIds.removeString (songId); // the tick toggles it off again
            sl->keys.erase (songId);
        }
        else
            sl->songIds.add (songId);
        library.saveSetlist (*sl);
        library.keepKeys (songId);
        refresh();
    }
    else
        askNewSetlist (songId); // the first one
}

void SetlistPanel::askName (const juce::String& title, const juce::String& initial, std::function<void (juce::String)> done)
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

juce::StringArray SetlistPanel::emptySetlists() const // the one you are in is kept
{
    juce::StringArray ids;
    for (const auto& s : library.setlists())
        if (s.songIds.isEmpty() && s.id != setlistId) ids.add (s.id);
    return ids;
}

void SetlistPanel::removeSetlists (const juce::StringArray& ids)
{
    for (const auto& id : ids) library.removeSetlist (id);
    refresh();
    if (onSetlistSwitched) onSetlistSwitched();
}

void SetlistPanel::askNewSetlist (const juce::String& firstSong)
{
    juce::Component::SafePointer<SetlistPanel> safe (this);
    askName ("Nuova scaletta", juce::Time::getCurrentTime().formatted ("Culto %d/%m"), [safe, firstSong] (juce::String n)
    {
        if (safe == nullptr) return;
        safe->setlistId = safe->library.addSetlist (n);
        if (firstSong.isNotEmpty()) safe->addToSetlist (firstSong);
        safe->refresh();
        if (safe->onSetlistSwitched) safe->onSetlistSwitched();
    });
}

void SetlistPanel::showSetlistMenu()
{
    const bool any = library.findSetlist (setlistId) != nullptr;
    const auto empties = emptySetlists();
    juce::PopupMenu m;
    m.addItem (1, "Nuova scaletta...");
    m.addItem (2, "Rinomina...", any);
    m.addItem (3, "Duplica", any);
    m.addSeparator();
    m.addItem (4, "Elimina scaletta", any);
    if (! empties.isEmpty())
        m.addItem (5, "Elimina le vuote (" + juce::String (empties.size()) + ")...");
    juce::Component::SafePointer<SetlistPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (setlistMenuButton), [safe] (int r)
    {
        if (safe == nullptr) return;
        auto& self = *safe;
        auto* sl = self.library.findSetlist (self.setlistId);
        if (r == 1)
            self.askNewSetlist ({});
        else if (r == 2 && sl != nullptr)
            self.askName ("Rinomina scaletta", sl->name, [safe] (juce::String n)
            {
                if (safe == nullptr) return;
                if (auto* s = safe->library.findSetlist (safe->setlistId)) { s->name = n; safe->library.saveSetlist (*s); }
                safe->refresh();
            });
        else if (r == 3 && sl != nullptr)
        {
            const auto from = *sl;
            const auto id = self.library.addSetlist (sl->name + " (copia)");
            if (auto* copy = self.library.findSetlist (id)) { copy->songIds = from.songIds; copy->keys = from.keys; copy->transitions = from.transitions; self.library.saveSetlist (*copy); }
            self.setlistId = id;
            self.refresh();
        }
        else if (r == 5)
        {
            const auto ids = self.emptySetlists();
            auto opts = juce::MessageBoxOptions().withTitle (ids.size() == 1 ? juce::String ("Eliminare la scaletta vuota?") : "Eliminare " + juce::String (ids.size()) + " scalette vuote?")
                            .withButton ("Elimina").withButton ("Annulla").withAssociatedComponent (&self);
            juce::AlertWindow::showAsync (opts, [safe, ids] (int b)
            {
                if (safe != nullptr && b == 1) safe->removeSetlists (ids);
            });
        }
        else if (r == 4 && sl != nullptr)
        {
            // it can't be undone: its name and how much is in it, unless there is nothing to lose
            if (sl->songIds.isEmpty()) { self.removeSetlists ({ sl->id }); return; }
            auto opts = juce::MessageBoxOptions().withTitle ("Eliminare \"" + sl->name + "\"?")
                            .withMessage ("Le canzoni restano in libreria.")
                            .withButton ("Elimina").withButton ("Annulla").withAssociatedComponent (&self);
            juce::AlertWindow::showAsync (opts, [safe, id = sl->id] (int b)
            {
                if (safe != nullptr && b == 1) safe->removeSetlists ({ id });
            });
        }
    });
}

void SetlistPanel::showSongMenu (const juce::String& songId, bool inSetlist, int row)
{
    juce::PopupMenu m;
    m.addItem (1, "Carica");
    if (inSetlist)
    {
        m.addItem (2, "Sposta su", row > 0);
        m.addItem (3, "Sposta giu'");
        m.addItem (4, "Togli dalla scaletta");
    }
    else
        m.addItem (5, "Aggiungi / togli dalla scaletta");
    m.addSeparator();
    const auto* chosen = library.findSong (songId);
    juce::StringArray others;
    if (chosen != nullptr && ! chosen->song.isEmpty())
    {
        juce::PopupMenu with;
        for (const bool same : { true, false }) // the ones with this title first
        {
            for (const auto& o : library.songs())
                if (o.id != songId && ! o.song.isEmpty() && pbc::sameTitle (o.song.title, chosen->song.title) == same)
                {
                    juce::PopupMenu::Item item { juce::String (o.song.title) };
                    others.add (o.id);
                    item.itemID = 999 + others.size();
                    item.shortcutKeyDescription = juce::String (o.song.key);
                    with.addItem (std::move (item));
                }
            if (same && ! others.isEmpty()) with.addSeparator();
        }
        m.addSubMenu ("Unisci con", with, ! others.isEmpty());
    }
    m.addItem (7, "Mostra il file del brano", chosen != nullptr && ! chosen->song.isEmpty());
    m.addItem (6, "Elimina dalla libreria (i file audio restano)");

    juce::Component::SafePointer<SetlistPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options(), [safe, songId, row, others] (int r)
    {
        if (safe == nullptr) return;
        auto& self = *safe;
        if (r >= 1000)
        {
            if (self.onMerge) self.onMerge (songId, others[r - 1000]);
            return;
        }
        auto* sl = self.library.findSetlist (self.setlistId);
        switch (r)
        {
            case 1: if (self.onSongChosen) self.onSongChosen (songId); break;
            case 2: if (sl && row > 0) { sl->songIds.move (row, row - 1); self.library.saveSetlist (*sl); } break;
            case 3: if (sl && row + 1 < sl->songIds.size()) { sl->songIds.move (row, row + 1); self.library.saveSetlist (*sl); } break;
            case 4: if (sl) { sl->keys.erase (songId); sl->songIds.remove (row); self.library.saveSetlist (*sl); } break;
            case 5: self.addToSetlist (songId); break;
            case 7: if (self.onExport) self.onExport (songId); break;
            case 6:
            {
                const auto* chosenSong = self.library.findSong (songId);
                auto opts = juce::MessageBoxOptions().withTitle ("Eliminare \"" + (chosenSong != nullptr ? juce::String (chosenSong->song.title) : juce::String()) + "\"?")
                                .withMessage ("I file audio restano.")
                                .withButton ("Elimina").withButton ("Annulla").withAssociatedComponent (&self);
                juce::AlertWindow::showAsync (opts, [safe, songId] (int b)
                {
                    if (safe == nullptr || b != 1) return;
                    safe->library.removeSong (songId);
                    safe->list->update();
                    if (safe->onSongRemovedFromLibrary) safe->onSongRemovedFromLibrary (songId);
                });
                break;
            }
            default: break;
        }
        self.list->update();
    });
}

void SetlistPanel::paint (juce::Graphics& g)
{
    if (ui::board()) return; // the card, or the black, is behind
    g.fillAll (ui::col::panel);
    g.setColour (ui::col::line);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
}

void SetlistPanel::resizedBoard()
{
    const bool small = ui::metrics.small;
    auto r = getLocalBounds();
    setlistBox.setBounds (24, 14, 172, 36);
    setlistMenuButton.setBounds (200, 14, 64, 36);
    switchButton.setText (showingLibrary ? "Scaletta" : "+ Libreria");
    switchButton.setBounds (16, r.getHeight() - (small ? 52 : 60), r.getWidth() - 32, small ? 40 : 44);
    r.setBottom (switchButton.getY() - 8);
    r.removeFromTop (small ? 54 : 80);
    for (auto* c : std::initializer_list<juce::Component*> { &importButton, &emptyButton, &search, &sortBox }) c->setVisible (showingLibrary);
    if (showingLibrary)
    {
        if (! small) r.setTop (60);
        auto row = r.removeFromTop (34).reduced (16, 0);
        sortBox.setBounds (row.removeFromRight (100));
        row.removeFromRight (8);
        search.setBounds (row);
        r.removeFromTop (8);
        auto bottom = r.removeFromBottom (small ? 36 : 40).reduced (16, 0);
        emptyButton.setBounds (bottom.removeFromRight (bottom.getWidth() / 2 - 4));
        importButton.setBounds (bottom.withTrimmedRight (8));
        r.removeFromBottom (8);
    }
    viewport.setBounds (r);
    list->setSize (r.getWidth() - (viewport.isVerticalScrollBarShown() ? 8 : 0), list->getHeight());
    list->update();
}

void SetlistPanel::resized()
{
    switchButton.setVisible (ui::board());
    setlistTab.setVisible (! ui::board());
    libraryTab.setVisible (! ui::board());
    if (ui::board()) { resizedBoard(); return; }
    importButton.setVisible (true);
    emptyButton.setVisible (true);
    auto r = getLocalBounds().withTrimmedRight (1);
    auto top = r.removeFromTop (52).reduced (10, 10);
    setlistMenuButton.setBounds (top.removeFromRight (36));
    top.removeFromRight (6);
    setlistBox.setBounds (top);

    auto tabs = r.removeFromTop (34).reduced (10, 0);
    setlistTab.setBounds (tabs.removeFromLeft (tabs.getWidth() / 2).withTrimmedRight (3));
    libraryTab.setBounds (tabs.withTrimmedLeft (3));
    r.removeFromTop (8);

    auto bottom = r.removeFromBottom (52).reduced (10, 9);
    importButton.setBounds (bottom.removeFromLeft (bottom.getWidth() * 3 / 5).withTrimmedRight (3));
    emptyButton.setBounds (bottom.withTrimmedLeft (3));

    search.setVisible (showingLibrary);
    sortBox.setVisible (showingLibrary);
    if (showingLibrary)
    {
        auto row = r.removeFromTop (34).reduced (10, 2);
        sortBox.setBounds (row.removeFromRight (98));
        row.removeFromRight (6);
        search.setBounds (row);
    }

    viewport.setBounds (r);
    list->setSize (r.getWidth() - (viewport.isVerticalScrollBarShown() ? 8 : 0), list->getHeight());
    list->update();
}

void SetlistPanel::lookAndFeelChanged()
{
    const bool b = ui::board();
    if (b) setlistBox.getProperties().set ("titolo", true);
    setlistMenuButton.setIcon (b ? ui::IconButton::Icon::None : ui::IconButton::Icon::Menu);
    setlistMenuButton.setText (b ? "Menu" : "");
    setlistMenuButton.setBare (b);
    setlistMenuButton.setFontSize (b ? ui::even (13.0f) : 12.0f);
    switchButton.setFontSize (14.0f);
    importButton.setFontSize (b ? ui::even (12.0f) : 12.0f);
    emptyButton.setFontSize (b ? ui::even (12.0f) : 12.0f);
    search.setIndents (b ? 14 : 9, 0);
    resized();
    for (auto* b : { &setlistBox, &sortBox })
    {
        b->setColour (juce::ComboBox::backgroundColourId, ui::col::panelHi);
        b->setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
        b->setColour (juce::ComboBox::textColourId, ui::col::text);
    }
    search.setTextToShowWhenEmpty ("Cerca...", ui::col::textFaint);
    search.setFont (ui::font (14.0f));
    search.applyFontToAllText (ui::font (14.0f));
    search.setColour (juce::TextEditor::backgroundColourId, ui::col::panelHi);
    search.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    search.setColour (juce::TextEditor::textColourId, ui::col::text);
    repaint();
}
