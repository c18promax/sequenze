#pragma once
#include <cmath>
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

// Shared look: dark graphite, one green accent, small caps labels. Header-only widgets.
namespace ui
{
namespace col
{
inline const juce::Colour bg        { 0xff111214 };
inline const juce::Colour panel     { 0xff181a1e };
inline const juce::Colour panelHi   { 0xff202328 };
inline const juce::Colour raised    { 0xff2a2e34 };
inline const juce::Colour line      { 0xff2a2d33 };
inline const juce::Colour text      { 0xffe8eaed };
inline const juce::Colour textDim   { 0xff8a9099 };
inline const juce::Colour textFaint { 0xff5b616a };
inline const juce::Colour accent    { 0xff45d07b };
inline const juce::Colour warn      { 0xffe6b93f };
inline const juce::Colour hot       { 0xffe5484d };
inline const juce::Colour solo      { 0xffe6b93f };
inline const juce::Colour mute      { 0xffe5484d };
} // namespace col

// Embedded fonts (SIL Open Font License, see app/fonts): Barlow Semi Condensed for the interface,
// IBM Plex Mono for clocks and numbers that must not jump around.
namespace fonts
{
juce::Typeface::Ptr medium();
juce::Typeface::Ptr semiBold();
juce::Typeface::Ptr bold();
juce::Typeface::Ptr mono();
} // namespace fonts

// Barlow is narrower than the system font: sizes are scaled up a little so the old values still fit.
inline juce::Font font (float size, bool bold = false)
{
    return juce::Font (juce::FontOptions (bold ? fonts::semiBold() : fonts::medium()).withHeight (size * 1.18f));
}

inline juce::Font heavy (float size)
{
    return juce::Font (juce::FontOptions (fonts::bold()).withHeight (size * 1.18f));
}

inline juce::Font mono (float size)
{
    return juce::Font (juce::FontOptions (fonts::mono()).withHeight (size * 1.05f));
}

// LookAndFeel: menus, combo boxes, dialogs use the same fonts and colours.
class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    juce::Font getPopupMenuFont() override { return font (15.0f); }
    juce::Font getComboBoxFont (juce::ComboBox& b) override { return font (juce::jmin (15.0f, (float) b.getHeight() * 0.6f)); }
    juce::Font getAlertWindowMessageFont() override { return font (15.0f); }
    juce::Font getAlertWindowTitleFont() override { return heavy (18.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return font (juce::jmin (15.0f, (float) h * 0.6f), true); }
    juce::Font getLabelFont (juce::Label& l) override { return font (l.getFont().getHeight() / 1.18f); }
};

// ---------------------------------------------------------------------------------------------
// Button with a drawn icon or a short text. Optional toggle state.
// ---------------------------------------------------------------------------------------------
class IconButton : public juce::Component
{
public:
    enum class Icon { None, Rewind, Play, Pause, Stop, Fade, Menu };

    explicit IconButton (Icon i = Icon::None, juce::String t = {}) : icon (i), text (std::move (t)) {}

    void setIcon (Icon i) { icon = i; repaint(); }
    void setText (const juce::String& t) { text = t; repaint(); }
    void setToggleable (bool b) { toggleable = b; }
    void setOn (bool b) { if (on != b) { on = b; repaint(); } }
    bool isOn() const { return on; }
    void setOnColour (juce::Colour c) { onColour = c; repaint(); }
    void setFontSize (float s) { fontSize = s; }

    std::function<void()> onClick;

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        auto fill = down ? col::raised.brighter (0.15f) : (hover ? col::raised : col::panelHi);
        if (on)
            fill = onColour.withAlpha (0.22f);

        g.setColour (fill);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (on ? onColour.withAlpha (0.9f) : col::line);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);

        const auto ink = on ? onColour : col::text;
        g.setColour (ink);

        if (icon == Icon::None)
        {
            g.setFont (font (fontSize, true));
            g.drawText (text, getLocalBounds(), juce::Justification::centred, false);
            return;
        }

        const auto c = r.getCentre();
        const float s = juce::jmin (r.getWidth(), r.getHeight()) * 0.30f;
        juce::Path p;
        switch (icon)
        {
            case Icon::Play:
                p.addTriangle (c.x - s * 0.7f, c.y - s, c.x - s * 0.7f, c.y + s, c.x + s * 1.1f, c.y);
                g.fillPath (p);
                break;
            case Icon::Pause:
                g.fillRoundedRectangle (c.x - s * 0.9f, c.y - s, s * 0.7f, s * 2.0f, 1.5f);
                g.fillRoundedRectangle (c.x + s * 0.2f, c.y - s, s * 0.7f, s * 2.0f, 1.5f);
                break;
            case Icon::Stop:
                g.fillRoundedRectangle (c.x - s * 0.9f, c.y - s * 0.9f, s * 1.8f, s * 1.8f, 2.0f);
                break;
            case Icon::Rewind:
                g.fillRoundedRectangle (c.x - s * 1.0f, c.y - s, s * 0.35f, s * 2.0f, 1.0f);
                p.addTriangle (c.x + s * 1.0f, c.y - s, c.x + s * 1.0f, c.y + s, c.x - s * 0.5f, c.y);
                g.fillPath (p);
                break;
            case Icon::Fade:
                p.startNewSubPath (c.x - s * 1.1f, c.y - s * 0.9f);
                p.cubicTo (c.x - s * 0.1f, c.y - s * 0.9f, c.x + s * 0.2f, c.y + s * 0.7f, c.x + s * 1.1f, c.y + s * 0.9f);
                g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                break;
            case Icon::Menu:
                for (int i = -1; i <= 1; ++i)
                    g.fillRoundedRectangle (c.x - s, c.y + (float) i * s * 0.7f - 1.0f, s * 2.0f, 2.0f, 1.0f);
                break;
            case Icon::None:
                break;
        }
    }

    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; down = false; repaint(); }
    void mouseDown (const juce::MouseEvent&) override { down = true; repaint(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool inside = getLocalBounds().contains (e.getPosition());
        down = false;
        if (inside)
        {
            if (toggleable)
                on = ! on;
            if (onClick)
                onClick();
        }
        repaint();
    }

private:
    Icon icon;
    juce::String text;
    bool toggleable = false, on = false, down = false, hover = false;
    juce::Colour onColour = col::accent;
    float fontSize = 12.0f;
};

// ---------------------------------------------------------------------------------------------
// Vertical level meter (peak in dB with a short hold).
// ---------------------------------------------------------------------------------------------
class LevelMeter : public juce::Component
{
public:
    void setLevel (float linearPeak)
    {
        const float db = linearPeak > 1.0e-5f ? 20.0f * std::log10 (linearPeak) : -100.0f;
        float newShown = db > shown ? db : juce::jmax (db, shown - 3.0f);
        if (db >= hold) { hold = db; holdAge = 0; }
        else if (++holdAge > 40) hold = juce::jmax (newShown, hold - 1.5f);

        if (std::abs (newShown - shown) > 0.05f || std::abs (hold - lastHoldPainted) > 0.05f)
        {
            shown = newShown;
            lastHoldPainted = hold;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colour (0xff0d0e10));
        g.fillRoundedRectangle (r, 2.0f);

        auto inner = r.reduced (1.0f);
        const float h = inner.getHeight();
        auto yFor = [&] (float db) { return inner.getBottom() - h * juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 66.0f); };

        const float top = yFor (shown);
        if (top < inner.getBottom())
        {
            juce::ColourGradient grad (col::hot, 0.0f, yFor (0.0f), col::accent, 0.0f, yFor (-18.0f), false);
            grad.addColour (0.25, col::warn);
            g.setGradientFill (grad);
            g.fillRect (juce::Rectangle<float> (inner.getX(), top, inner.getWidth(), inner.getBottom() - top));
        }

        g.setColour (juce::Colour (0xff0d0e10)); // segment gaps
        for (float y = inner.getBottom() - 3.0f; y > inner.getY(); y -= 3.0f)
            g.fillRect (inner.getX(), y, inner.getWidth(), 1.0f);

        if (hold > -59.0f)
        {
            g.setColour (hold > -0.5f ? col::hot : col::text.withAlpha (0.85f));
            g.fillRect (inner.getX(), yFor (hold), inner.getWidth(), 1.5f);
        }
    }

private:
    float shown = -100.0f, hold = -100.0f, lastHoldPainted = -100.0f;
    int holdAge = 0;
};

// ---------------------------------------------------------------------------------------------
// Vertical fader in dB (-inf .. +6). Relative drag (shift = fine), double click = 0 dB.
// ---------------------------------------------------------------------------------------------
class Fader : public juce::Component
{
public:
    static constexpr float minDb = -60.0f, maxDb = 6.0f, unityPos = 0.78f;

    std::function<void (float)> onValueChange; // dB, <= -59.5 means -inf

    void setAccent (juce::Colour c) { accent = c; repaint(); }
    float getDb() const { return db; }

    void setDb (float newDb, bool notify)
    {
        newDb = juce::jlimit (minDb, maxDb, newDb);
        if (newDb == db)
            return;
        db = newDb;
        repaint();
        if (notify && onValueChange)
            onValueChange (db);
    }

    static float dbToPos (float d)
    {
        if (d >= 0.0f)
            return unityPos + (1.0f - unityPos) * (d / maxDb);
        const float t = juce::jlimit (0.0f, 1.0f, (d - minDb) / (0.0f - minDb));
        return unityPos * std::pow (t, 0.55f);
    }

    static float posToDb (float p)
    {
        p = juce::jlimit (0.0f, 1.0f, p);
        if (p >= unityPos)
            return maxDb * (p - unityPos) / (1.0f - unityPos);
        const float t = std::pow (p / unityPos, 1.0f / 0.55f);
        return minDb + t * (0.0f - minDb);
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        const float capH = 26.0f;
        const float trackTop = area.getY() + capH * 0.5f;
        const float trackH = area.getHeight() - capH;
        const float cx = area.getCentreX();
        auto yFor = [&] (float d) { return trackTop + trackH * (1.0f - dbToPos (d)); };

        // groove
        g.setColour (juce::Colour (0xff0b0c0e));
        g.fillRoundedRectangle (cx - 2.0f, trackTop, 4.0f, trackH, 2.0f);

        // scale
        g.setFont (font (9.0f));
        for (float d : { 6.0f, 0.0f, -6.0f, -12.0f, -24.0f, -40.0f })
        {
            const float y = yFor (d);
            g.setColour (std::abs (d) < 0.01f ? col::textDim : col::textFaint);
            g.fillRect (cx - 14.0f, y, 8.0f, 1.0f);
            g.fillRect (cx + 6.0f, y, 8.0f, 1.0f);
        }

        // cap
        const float y = yFor (db);
        const auto cap = juce::Rectangle<float> (cx - 17.0f, y - capH * 0.5f, 34.0f, capH);
        g.setColour (juce::Colour (0xff3a3f47));
        g.fillRoundedRectangle (cap, 4.0f);
        g.setColour (juce::Colour (0xff555b65));
        g.drawRoundedRectangle (cap.reduced (0.5f), 4.0f, 1.0f);
        g.setColour (juce::Colour (0xff1d2024));
        g.fillRect (cap.getX() + 5.0f, cap.getCentreY() - 3.0f, cap.getWidth() - 10.0f, 1.0f);
        g.fillRect (cap.getX() + 5.0f, cap.getCentreY() + 2.0f, cap.getWidth() - 10.0f, 1.0f);
        g.setColour (db <= -59.5f ? col::textFaint : accent);
        g.fillRect (cap.getX() + 3.0f, cap.getCentreY() - 0.75f, cap.getWidth() - 6.0f, 1.5f);
    }

    void mouseDown (const juce::MouseEvent&) override { startPos = dbToPos (db); }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float trackH = (float) getHeight() - 26.0f;
        const float scale = e.mods.isShiftDown() ? 0.2f : 1.0f;
        const float p = startPos - (float) e.getDistanceFromDragStartY() / trackH * scale;
        setDb (snapUnity (posToDb (p)), true);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override { setDb (0.0f, true); }

    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w) override
    {
        setDb (db + w.deltaY * 12.0f * (w.isReversed ? -1.0f : 1.0f), true);
    }

private:
    static float snapUnity (float d) { return std::abs (d) < 0.6f ? 0.0f : d; }

    float db = 0.0f, startPos = 0.0f;
    juce::Colour accent = col::accent;
};

inline juce::String dbText (float db)
{
    if (db <= -59.5f)
        return juce::String (juce::CharPointer_UTF8 ("-\xe2\x88\x9e"));
    return (db > 0.05f ? "+" : "") + juce::String (db, 1);
}
} // namespace ui
