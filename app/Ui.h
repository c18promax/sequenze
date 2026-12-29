#pragma once
#include <cmath>
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

// Shared look: dark graphite, one green accent, small caps labels. Header-only widgets.
namespace ui
{
// The colours of the current skin (set by applySkin; read at paint time, so a new skin shows at once)
namespace col
{
inline juce::Colour bg        { 0xff111214 };
inline juce::Colour panel     { 0xff181a1e };
inline juce::Colour panelHi   { 0xff202328 };
inline juce::Colour raised    { 0xff2a2e34 };
inline juce::Colour line      { 0xff2a2d33 };
inline juce::Colour text      { 0xffe8eaed };
inline juce::Colour textDim   { 0xffa3a9b2 };
inline juce::Colour textFaint { 0xff868d97 };
inline juce::Colour accent    { 0xff45d07b };
inline juce::Colour warn      { 0xffe6b93f };
inline juce::Colour hot       { 0xffe5484d };
inline juce::Colour solo      { 0xffe6b93f };
inline juce::Colour mute      { 0xffe5484d };
} // namespace col

// Skins (like REAPER's themes): colours, corners and type.
enum class Skin { Sequenze = 0, Ableton = 1, Equilibrio = 2, EquilibrioV2 = 3, Orologio = 4 }; // saved by number: new ones at the end
constexpr int skinCount = 5;
inline Skin currentSkin = Skin::Sequenze;
// The two skins with the other layout ("la tavola"): the setlist in a column of its own, a big title, the clock and the
// transport on the right, the round buttons at the bottom right. The older skins never go through this code.
inline bool board() { return currentSkin == Skin::EquilibrioV2 || currentSkin == Skin::Orologio; }
struct Metrics // the measures that change with the layout
{
    int headerW = 118, rulerH = 24, sectionH = 32; // timeline
    int stripW = 78, nameRowsH = 42;               // mixer
    bool small = false;                            // board, low window: tighter
};
inline Metrics metrics;
inline float cornerScale = 1.0f;
inline float corner (float r) { return r * cornerScale; }
inline bool glass = false;               // Equilibrio: see-through panels over a soft coloured light
inline juce::Colour glowWarm { 0xffd98a3f }, glowCool { 0xff4c5bd4 };
inline const char* skinName (Skin s) { return s == Skin::EquilibrioV2 ? "Equilibrio V2" : s == Skin::Orologio ? "Orologio" : s == Skin::Ableton ? "Ableton" : s == Skin::Equilibrio ? "Equilibrio" : "Sequenze"; }
// a colour of the skin made opaque (for menus and dialogs, which are windows of their own)
inline juce::Colour solid (juce::Colour c) { return c.isOpaque() ? c : col::bg.overlaidWith (c); }
inline void applySkin (Skin s)
{
    currentSkin = s;
    glass = s == Skin::Equilibrio || s == Skin::EquilibrioV2;
    metrics = {};
    if (board()) { metrics.headerW = 108; metrics.rulerH = 36; metrics.sectionH = 32; metrics.stripW = 96; metrics.nameRowsH = 37; }
    if (s == Skin::EquilibrioV2)
    {
        // Equilibrio with the layout of the board: glass cards over the two lights, mint for what is on
        col::bg = juce::Colour (0xff111317);
        col::panel = juce::Colour (0x0dffffff);
        col::panelHi = juce::Colour (0xff23262c);
        col::raised = juce::Colour (0xff2e323a);
        col::line = juce::Colour (0xff30343c);
        col::text = juce::Colour (0xffeef1f6);
        col::textDim = juce::Colour (0xff9aa3b2);
        col::textFaint = juce::Colour (0xff8a93a3);
        col::accent = juce::Colour (0xff7ee2b8);
        col::warn = juce::Colour (0xffe8b25a);
        col::hot = juce::Colour (0xffee5a5f);
        col::solo = juce::Colour (0xffe8b25a);
        col::mute = juce::Colour (0xffee5a5f);
        cornerScale = 1.7f;
    }
    else if (s == Skin::Orologio)
    {
        // a Braun clock: black, white figures, one yellow hand. Flat
        col::bg = juce::Colour (0xff000000);
        col::panel = juce::Colour (0xff000000);
        col::panelHi = juce::Colour (0xff141413);
        col::raised = juce::Colour (0xff242422);
        col::line = juce::Colour (0xff2e2e2c);
        col::text = juce::Colour (0xfff4f3ef);
        col::textDim = juce::Colour (0xff8d8d88);
        col::textFaint = juce::Colour (0xff85857f);
        col::accent = juce::Colour (0xfff2cc3a);
        col::warn = juce::Colour (0xffe8873a);
        col::hot = juce::Colour (0xffe5484d);
        col::solo = juce::Colour (0xfff2cc3a);
        col::mute = juce::Colour (0xffe5484d);
        cornerScale = 1.7f;
    }
    else if (s == Skin::Equilibrio)
    {
        // the concept "Equilibrio": the same layout, graphite with see-through glass panels, soft corners,
        // mint for what is on, a warm light from above and a cool one from below
        col::bg = juce::Colour (0xff111317);
        col::panel = juce::Colour (0x0fffffff);
        col::panelHi = juce::Colour (0x17ffffff);
        col::raised = juce::Colour (0x24ffffff);
        col::line = juce::Colour (0x1cffffff);
        col::text = juce::Colour (0xffeef1f6);
        col::textDim = juce::Colour (0xffa8b0be);
        col::textFaint = juce::Colour (0xff8a93a3);
        col::accent = juce::Colour (0xff7ee2b8);
        col::warn = juce::Colour (0xffe8b25a);
        col::hot = juce::Colour (0xffee5a5f);
        col::solo = juce::Colour (0xffe8b25a);
        col::mute = juce::Colour (0xffee5a5f);
        cornerScale = 1.7f;
    }
    else if (s == Skin::Ableton)
    {
        // Live's dark theme: neutral greys, flat and nearly square, orange for what is on, blue for solo
        col::bg = juce::Colour (0xff1c1c1c);
        col::panel = juce::Colour (0xff282828);
        col::panelHi = juce::Colour (0xff353535);
        col::raised = juce::Colour (0xff464646);
        col::line = juce::Colour (0xff121212);
        col::text = juce::Colour (0xffdcdcdc);
        col::textDim = juce::Colour (0xffb6b6b6);
        col::textFaint = juce::Colour (0xff9e9e9e);
        col::accent = juce::Colour (0xffffa53a);
        col::warn = juce::Colour (0xffffe14d);
        col::hot = juce::Colour (0xffff5a3c);
        col::solo = juce::Colour (0xff5ab4ff);
        col::mute = juce::Colour (0xffff5a3c);
        cornerScale = 0.3f;
    }
    else
    {
        col::bg = juce::Colour (0xff111214);
        col::panel = juce::Colour (0xff181a1e);
        col::panelHi = juce::Colour (0xff202328);
        col::raised = juce::Colour (0xff2a2e34);
        col::line = juce::Colour (0xff2a2d33);
        col::text = juce::Colour (0xffe8eaed);
        col::textDim = juce::Colour (0xffa3a9b2);
        col::textFaint = juce::Colour (0xff868d97);
        col::accent = juce::Colour (0xff45d07b);
        col::warn = juce::Colour (0xffe6b93f);
        col::hot = juce::Colour (0xffe5484d);
        col::solo = juce::Colour (0xffe6b93f);
        col::mute = juce::Colour (0xffe5484d);
        cornerScale = 1.0f;
    }
}

// Embedded fonts (SIL Open Font License, see app/fonts): Barlow Semi Condensed for the interface,
// IBM Plex Mono for clocks and numbers that must not jump around.
namespace fonts
{
juce::Typeface::Ptr medium();
juce::Typeface::Ptr semiBold();
juce::Typeface::Ptr bold();
juce::Typeface::Ptr mono();
juce::Typeface::Ptr interMedium();
juce::Typeface::Ptr interSemiBold();
juce::Typeface::Ptr interBold();
juce::Typeface::Ptr hankenMedium();
juce::Typeface::Ptr hankenSemiBold();
juce::Typeface::Ptr hankenBold();
} // namespace fonts

// Barlow is narrower than the system font: sizes are scaled up a little so the old values still fit.
// The Ableton and Equilibrio skins use Inter (wider: about the old size).
inline bool interSkin() { return currentSkin != Skin::Sequenze; }

inline bool boldText = false; // Settings, Aspetto: every text in the heaviest weight
inline juce::Font heavy (float size);
inline juce::Font font (float size, bool bold = false)
{
    if (boldText)
        return heavy (size);
    if (currentSkin == Skin::Orologio)
        return juce::Font (juce::FontOptions (bold ? fonts::hankenSemiBold() : fonts::hankenMedium()).withHeight (size * 1.16f));
    if (interSkin())
        return juce::Font (juce::FontOptions (bold ? fonts::interSemiBold() : fonts::interMedium()).withHeight (size * 1.02f));
    return juce::Font (juce::FontOptions (bold ? fonts::semiBold() : fonts::medium()).withHeight (size * 1.18f));
}

inline juce::Font heavy (float size)
{
    if (currentSkin == Skin::Orologio)
        return juce::Font (juce::FontOptions (fonts::hankenBold()).withHeight (size * 1.18f));
    if (interSkin())
        return juce::Font (juce::FontOptions (fonts::interBold()).withHeight (size * 1.04f));
    return juce::Font (juce::FontOptions (fonts::bold()).withHeight (size * 1.18f));
}

// The board: sizes in pixels as in the drawing (the size of the letters, not of the line), weight 500, 600 or 700
inline juce::Font px (float size, int weight = 500)
{
    if (boldText) weight = 700;
    const bool h = currentSkin == Skin::Orologio;
    const auto face = weight >= 700 ? (h ? fonts::hankenBold() : fonts::interBold())
                    : weight >= 600 ? (h ? fonts::hankenSemiBold() : fonts::interSemiBold()) : (h ? fonts::hankenMedium() : fonts::interMedium());
    return juce::Font (juce::FontOptions (face).withPointHeight (size));
}
// A text too long for its place is written smaller (never squeezed), on the same middle line; only below `least` it is cut
inline void drawShrunk (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, float size, int weight, juce::Justification j, float least)
{
    auto f = px (size, weight);
    if (const float w = juce::GlyphArrangement::getStringWidth (f, text); w > r.getWidth() - 1.0f && w > 0.0f)
        f = px (juce::jmax (least, std::floor (size * (r.getWidth() - 1.0f) / w * 4.0f) / 4.0f), weight);
    g.setFont (f);
    g.drawText (text, r, j, true);
}
// Hanken Grotesk is a little smaller than Inter at the same size: one pixel more in buttons and labels, and they look the same
inline float even (float size) { return currentSkin == Skin::Orologio ? size + 1.0f : size; }
inline juce::Colour ink() { return currentSkin == Skin::Orologio ? juce::Colour (0xff000000) : juce::Colour (0xff0d1a14); } // on the accent
inline juce::Colour tint (juce::Colour part) { return part.withMultipliedSaturation (0.86f).withBrightness (juce::jmax (0.84f, part.getBrightness())); } // a part's colour, as a thin line on dark

inline juce::Font mono (float size)
{
    return juce::Font (juce::FontOptions (fonts::mono()).withHeight (size * 1.05f));
}

// LookAndFeel: menus, combo boxes, dialogs use the same fonts and colours.
class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void refreshColours(); // after applySkin
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;
    void drawComboBox (juce::Graphics&, int w, int h, bool down, int bx, int by, int bw, int bh, juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawPopupMenuBackground (juce::Graphics&, int w, int h) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>&, bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                            bool hasSubMenu, const juce::String& text, const juce::String& shortcut, const juce::Drawable* icon, const juce::Colour* textColour) override;
    void drawPopupMenuSectionHeader (juce::Graphics&, const juce::Rectangle<int>&, const juce::String&) override;
    void getIdealPopupMenuItemSize (const juce::String&, bool isSeparator, int standardHeight, int& w, int& h) override;
    int getPopupMenuBorderSize() override { return 6; }
    int getMenuWindowFlags() override;
    void fillTextEditorBackground (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int w, int h, juce::TextEditor&) override;
    juce::Font getPopupMenuFont() override { return font (15.0f); }
    juce::Font getComboBoxFont (juce::ComboBox& b) override { if (board()) return isTitle (b) ? px (even (15.0f), 700) : px (juce::jmin (13.0f, (float) b.getHeight() * 0.5f), 600); return font (juce::jmin (15.0f, (float) b.getHeight() * 0.6f)); }
    juce::AlertWindow* createAlertWindow (const juce::String& title, const juce::String& message, const juce::String& button1, const juce::String& button2,
                                          const juce::String& button3, juce::MessageBoxIconType, int numButtons, juce::Component* associated) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getAlertWindowMessageFont() override { return font (15.0f); }
    juce::Font getAlertWindowTitleFont() override { return heavy (18.0f); }
    juce::Font getTextButtonFont (juce::TextButton&, int h) override { return font (juce::jmin (15.0f, (float) h * 0.6f), true); }
    static bool isTitle (juce::Component& c) { return c.getProperties().contains ("titolo"); } // board: a word with its triangle, no box
    juce::Font getLabelFont (juce::Label& l) override { return board() ? l.getFont() : font (l.getFont().getHeight() / 1.18f); }
};

// Every question of the app: a round card in the middle of the window, few words, the thing to do on the right
// (in the accent colour, red when it deletes) and the way out on the left. A name beside each field.
class Dialog : public juce::AlertWindow
{
public:
    Dialog (const juce::String& title, const juce::String& message = {}, juce::Component* over = nullptr);
    void addTextEditor (const juce::String& name, const juce::String& contents, const juce::String& label = {});
    void addComboBox (const juce::String& name, const juce::StringArray& items, const juce::String& label = {});
    void addCustomComponent (juce::Component*);
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

private:
    void arrange();
    struct Row { juce::Component* c; juce::String label; };
    std::vector<Row> rows;
    juce::String message;
    juce::Component::SafePointer<juce::Component> over;
    int titleH = 0, messageH = 0;
    static constexpr int edge = 24, labelW = 96;
};

// ---------------------------------------------------------------------------------------------
// Button with a drawn icon or a short text. Optional toggle state.
// ---------------------------------------------------------------------------------------------
// A song's cover as a background: blurred until only its colours are left, as dark as the writing over it needs.
// Small (the painter stretches it) and slightly grained, so that the dark shades make no steps.
juce::Image coverLight (const juce::Image& cover, int w, int h, juce::Colour base);

class IconButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Icon { None, Rewind, Play, Pause, Stop, Fade, Menu, TriDown, TriRight, TriUp, Metronome }; // Tri*: a small disclosure triangle + text

    explicit IconButton (Icon i = Icon::None, juce::String t = {}) : icon (i), text (std::move (t)) {}

    // (called at every tick of the timer: they repaint only when something really changes)
    void setIcon (Icon i) { if (icon != i) { icon = i; repaint(); } }
    void setText (const juce::String& t) { if (text != t) { text = t; repaint(); } }
    void setToggleable (bool b) { toggleable = b; }
    void setOn (bool b) { if (on != b) { on = b; repaint(); } }
    bool isOn() const { return on; }
    // the skin's accent unless another colour is given (a skin change then shows at once)
    void setOnColour (juce::Colour c)
    {
        followAccent = (c == col::accent);
        if (onColour != c) { onColour = c; repaint(); }
    }
    void setKeepColour (bool b) { keepColour = b; } // board: on in its own colour, not the accent
    void setFontSize (float s) { if (fontSize != s) { fontSize = s; repaint(); } }

    void setBare (bool b) { bare = b; repaint(); } // text only, no box (tabs, small tools)
    void setSolidOn (bool b) { solidOn = b; repaint(); } // on = full colour, to be seen from a distance (mute, solo)
    void setMain (bool b) { if (mainOne != b) { mainOne = b; repaint(); } }         // board: always in the accent colour (Play)
    void setOutlined (bool b) { if (outlined != b) { outlined = b; repaint(); } }  // board: the ring only
    void setTriAfter (bool b) { if (triAfter != b) { triAfter = b; repaint(); } }  // board: the triangle after the word
    void setAlignLeft (bool b) { alignLeft = b; repaint(); } // text on the left (lists)
    void enablementChanged() override { repaint(); }

    std::function<void()> onClick;
    void click() { if (toggleable) setOn (! on); if (onClick) onClick(); } // from outside: as if pressed

    void paint (juce::Graphics& g) override
    {
        if (followAccent)
            onColour = col::accent;
        if (board()) { paintBoard (g); return; }
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        // no outline: a quiet fill at rest (none at all for `bare` buttons), a tint of its colour when on
        const float dim = isEnabled() ? 1.0f : 0.35f;
        auto fill = down ? col::raised.brighter (0.15f) : (hover ? col::raised : (bare ? juce::Colours::transparentBlack : col::panelHi));
        if (on)
            fill = solidOn ? (hover ? onColour.brighter (0.15f) : onColour) : onColour.withAlpha (bare ? 0.10f : hover ? 0.28f : 0.20f);
        if (! fill.isTransparent())
        {
            g.setColour (fill.withMultipliedAlpha (dim));
            g.fillRoundedRectangle (r, ui::corner (7.0f));
        }

        const auto ink = (on ? (solidOn ? solid (col::bg) : onColour) : (bare ? col::textDim : col::text)).withMultipliedAlpha (dim);
        g.setColour (ink);

        if (icon == Icon::None)
        {
            g.setFont (font (fontSize, true));
            if (alignLeft) g.drawText (text, getLocalBounds().reduced (12, 0), juce::Justification::centredLeft, true);
            else           g.drawText (text, getLocalBounds().reduced (4, 0), juce::Justification::centred, alignLeft);
            return;
        }

        if (icon == Icon::TriDown || icon == Icon::TriRight || icon == Icon::TriUp)
        {
            // a filled triangle like the Finder's folders: down = open, right = closed
            // alone: in the middle of the button; with text: triangle and text centred together
            const float t = 4.5f;
            const auto f = font (fontSize, true);
            const float textW = text.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (f, text);
            const float groupW = t * 2.0f + (text.isEmpty() ? 0.0f : 8.0f + textW);
            const float left = alignLeft ? r.getX() + 2.0f : r.getCentreX() - groupW * 0.5f;
            const float tx = left + t, ty = r.getCentreY() - (text.isEmpty() ? t * 0.1f : 0.0f);
            juce::Path tri;
            if (icon == Icon::TriDown) tri.addTriangle (tx - t, ty - t * 0.6f, tx + t, ty - t * 0.6f, tx, ty + t * 0.8f);
            else if (icon == Icon::TriUp) tri.addTriangle (tx - t, ty + t * 0.6f, tx + t, ty + t * 0.6f, tx, ty - t * 0.8f);
            else                       tri.addTriangle (tx - t * 0.6f, ty - t, tx - t * 0.6f, ty + t, tx + t * 0.8f, ty);
            g.fillPath (tri);
            if (text.isNotEmpty())
            {
                g.setFont (f);
                g.drawText (text, juce::Rectangle<float> (left + t * 2.0f + 8.0f, r.getY(), textW + 4.0f, r.getHeight()),
                            juce::Justification::centredLeft, false);
            }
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
                g.fillRoundedRectangle (c.x - s * 0.9f, c.y - s, s * 0.7f, s * 2.0f, ui::corner (1.5f));
                g.fillRoundedRectangle (c.x + s * 0.2f, c.y - s, s * 0.7f, s * 2.0f, ui::corner (1.5f));
                break;
            case Icon::Stop:
                g.fillRoundedRectangle (c.x - s * 0.9f, c.y - s * 0.9f, s * 1.8f, s * 1.8f, ui::corner (2.0f));
                break;
            case Icon::Rewind:
                g.fillRoundedRectangle (c.x - s * 1.0f, c.y - s, s * 0.35f, s * 2.0f, ui::corner (1.0f));
                p.addTriangle (c.x + s * 1.0f, c.y - s, c.x + s * 1.0f, c.y + s, c.x - s * 0.5f, c.y);
                g.fillPath (p);
                break;
            case Icon::Fade:
                p.startNewSubPath (c.x - s * 1.1f, c.y - s * 0.9f);
                p.cubicTo (c.x - s * 0.1f, c.y - s * 0.9f, c.x + s * 0.2f, c.y + s * 0.7f, c.x + s * 1.1f, c.y + s * 0.9f);
                g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                break;
            case Icon::Metronome:
            {
                juce::Path body; // a metronome: a tall trapezoid with its arm
                body.startNewSubPath (c.x - s * 0.45f, c.y - s * 1.0f);
                body.lineTo (c.x + s * 0.45f, c.y - s * 1.0f);
                body.lineTo (c.x + s * 0.95f, c.y + s * 1.0f);
                body.lineTo (c.x - s * 0.95f, c.y + s * 1.0f);
                body.closeSubPath();
                g.strokePath (body, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.drawLine (c.x, c.y + s * 0.6f, c.x + s * 0.75f, c.y - s * 1.15f, 1.8f);
                break;
            }
            case Icon::Menu:
                for (int i = -1; i <= 1; ++i)
                    g.fillRoundedRectangle (c.x - s, c.y + (float) i * s * 0.7f - 1.0f, s * 2.0f, 2.0f, ui::corner (1.0f));
                break;
            case Icon::None:
            case Icon::TriDown:
            case Icon::TriRight:
            case Icon::TriUp:
                break;
        }
    }

    void paintBoard (juce::Graphics&);

    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; down = false; repaint(); }
    void setActsOnPress (bool b) { onPress = b; } // at once, not on release (tapping the tempo)
    void mouseDown (const juce::MouseEvent&) override { down = true; repaint(); if (onPress && onClick) onClick(); }
    void mouseUp (const juce::MouseEvent& e) override
    {
        // (not pressed: the press went to close a panel, its release must not open it again)
        const bool inside = down && ! onPress && getLocalBounds().contains (e.getPosition());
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
    bool toggleable = false, on = false, down = false, hover = false, bare = false, alignLeft = false;
    bool onPress = false, solidOn = false, mainOne = false, outlined = false, triAfter = false;
    juce::Colour onColour = col::accent;
    bool followAccent = true, keepColour = false;
    float fontSize = 12.0f;
};

void drawRepeat (juce::Graphics&, juce::Rectangle<float> box); // the repeat sign of the board

// Straight lines between points { dB, position }: the scales of faders and meters
template <size_t N>
inline float alongMarks (const std::pair<float, float> (&marks)[N], float db)
{
    if (db <= marks[0].first) return marks[0].second;
    for (size_t i = 1; i < N; ++i)
        if (db <= marks[i].first)
            return juce::jmap (db, marks[i - 1].first, marks[i].first, marks[i - 1].second, marks[i].second);
    return marks[N - 1].second;
}

// ---------------------------------------------------------------------------------------------
// Vertical level meter (peak in dB with a short hold).
// ---------------------------------------------------------------------------------------------
class LevelMeter : public juce::Component
{
public:
    bool setLevel (float linearPeak) // true if a pixel moves
    {
        bool drawn = false;
        const float db = linearPeak > 1.0e-5f ? 20.0f * std::log10 (linearPeak) : -100.0f;
        float newShown = db > shown ? db : juce::jmax (db, shown - 3.0f);
        if (db >= hold) { hold = db; holdAge = 0; }
        else if (++holdAge > 40) hold = juce::jmax (newShown, hold - 1.5f);

        shown = newShown;
        // repaint only when a pixel moves, and only the rows between the old and the new position
        const int y = yOf (shown), hy = yOf (hold);
        if (y != paintedY)
        {
            repaint (0, juce::jmin (y, paintedY) - 1, getWidth(), std::abs (y - paintedY) + 3);
            paintedY = y;
            drawn = true;
        }
        if (hy != paintedHoldY)
        {
            repaint (0, hy - 2, getWidth(), 5);
            repaint (0, paintedHoldY - 2, getWidth(), 5);
            paintedHoldY = hy;
            drawn = true;
        }
        return drawn;
    }
    void resized() override { paintedY = yOf (shown); paintedHoldY = yOf (hold); }
    bool moving() const { return shown > -60.0f || hold > -60.0f; }

    // 0 dB at the top; 0..-18 dB, where the ear works, on more than half of the height
    static float scalePos (float db)
    {
        static constexpr std::pair<float, float> marks[] = { { -60.0f, 0.0f }, { -36.0f, 0.13f }, { -24.0f, 0.29f }, { -18.0f, 0.42f }, { 0.0f, 1.0f } };
        return alongMarks (marks, db);
    }

    void paint (juce::Graphics& g) override
    {
        // a wide bar, no numbers: easy to read from a distance
        auto bar = getLocalBounds().toFloat();
        const float top = bar.getY(), h = bar.getHeight(), bottom = top + h;
        const bool onBoard = board();
        auto yFor = [&] (float db) { return top + h * (1.0f - scalePos (db)); };

        g.setColour (onBoard ? col::panelHi : juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (bar, onBoard ? 3.0f : ui::corner (2.0f));
        const auto inner = onBoard ? bar : bar.reduced (1.0f, 1.0f);
        const float yTop = juce::jmax (inner.getY(), yFor (shown));
        if (shown > -60.0f && yTop < inner.getBottom())
        {
            // three plain zones: fine, loud, too loud
            auto zone = [&] (float from, float to, juce::Colour c)
            {
                const float a = juce::jmax (yTop, yFor (to)), b = juce::jmin (inner.getBottom(), yFor (from));
                if (b <= a) return;
                g.setColour (c);
                g.fillRect (inner.getX(), a, inner.getWidth(), b - a);
            };
            zone (-100.0f, -8.0f, col::accent);
            zone (-8.0f, -1.0f, col::warn);
            zone (-1.0f, 20.0f, col::hot);
        }
        if (hold > -60.0f)
        {
            g.setColour (hold > -0.5f ? col::hot : col::text.withAlpha (0.75f));
            g.fillRect (inner.getX(), juce::jmax (inner.getY(), yFor (hold) - 1.0f), inner.getWidth(), 2.0f);
        }
        juce::ignoreUnused (bottom);
    }

private:
    int yOf (float db) const { return (int) std::floor ((float) getHeight() * (1.0f - scalePos (db))); }

    float shown = -100.0f, hold = -100.0f;
    int paintedY = 0, paintedHoldY = 0;
    int holdAge = 0;
};

// ---------------------------------------------------------------------------------------------
// Vertical fader in dB (-inf .. +6). Relative drag (shift = fine), double click = 0 dB.
// ---------------------------------------------------------------------------------------------
class Fader : public juce::Component
{
public:
    static constexpr float minDb = -60.0f, maxDb = 6.0f, unityPos = 0.84f;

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

    // Where the cap sits. The ear hears 0..-18 dB best: half of the travel is there; from -24 down it is only a way out.
    static constexpr std::pair<float, float> marks[] = { { minDb, 0.0f }, { -48.0f, 0.05f }, { -36.0f, 0.12f }, { -24.0f, 0.23f }, { -18.0f, 0.33f },
                                                         { -12.0f, 0.48f }, { -6.0f, 0.66f }, { 0.0f, unityPos }, { maxDb, 1.0f } };
    static float dbToPos (float d) { return alongMarks (marks, d); }
    static float posToDb (float p)
    {
        for (size_t i = 1; i < std::size (marks); ++i)
            if (p <= marks[i].second)
                return juce::jmap (juce::jmax (0.0f, p), marks[i - 1].second, marks[i].second, marks[i - 1].first, marks[i].first);
        return maxDb;
    }

    static constexpr float capH = 28.0f, capW = 18.0f;
    static float capHeight() { return board() ? (metrics.small ? 30.0f : 36.0f) : capH; }
    void setMain (bool b) { mainOne = b; repaint(); } // board: the master's cap in the accent colour

    // the vertical range the cap's centre travels (meters use it to line up with the fader)
    static juce::Rectangle<int> travel (juce::Rectangle<int> faderBounds)
    {
        return faderBounds.withTrimmedTop ((int) (capHeight() * 0.5f)).withTrimmedBottom ((int) (capHeight() * 0.5f));
    }

    void paintBoard (juce::Graphics& g)
    {
        // the slot 13 px from the right edge, the numbers on its left, a tall cap with a black line
        const float ch = capHeight(), cw = 26.0f;
        const float cx = (float) getWidth() - cw * 0.5f, trackTop = ch * 0.5f, trackH = (float) getHeight() - ch;
        auto yFor = [&] (float d) { return trackTop + trackH * (1.0f - dbToPos (d)); };
        g.setColour (col::line);
        g.fillRoundedRectangle (cx - 2.5f, trackTop, 5.0f, trackH, 2.5f);
        g.setFont (px (9.5f, 600));
        std::vector<float> taken;
        for (int d : { 0, 6, -6, -12, -24, -60, -18, -40 }) // the ones that matter first, the others where there is room
        {
            const float ty = yFor ((float) d);
            bool room = true;
            for (float t : taken) room &= std::abs (t - ty) >= 12.5f;
            if (! room) continue;
            taken.push_back (ty);
            g.setColour (d == 0 ? col::text : col::textDim);
            g.drawText (d > 0 ? "+" + juce::String (d) : juce::String (std::abs (d)), juce::Rectangle<float> (0.0f, ty - 6.0f, cx - 20.0f, 12.0f), juce::Justification::centredRight, false);
        }
        const auto cap = juce::Rectangle<float> (cx - cw * 0.5f, yFor (db) - ch * 0.5f, cw, ch);
        g.setColour (db <= -59.5f ? col::textDim : mainOne ? col::accent : col::text);
        g.fillRoundedRectangle (cap, 8.0f);
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (cap.withSizeKeepingCentre (18.0f, 3.0f), 1.0f);
    }

    void paint (juce::Graphics& g) override
    {
        if (board()) { paintBoard (g); return; }
        auto area = getLocalBounds().toFloat();
        const float trackTop = area.getY() + capH * 0.5f;
        const float trackH = area.getHeight() - capH;
        const float cx = area.getRight() - capW * 0.5f - 4.0f; // cap hugs the meter on its right
        auto yFor = [&] (float d) { return trackTop + trackH * (1.0f - dbToPos (d)); };

        // thin dark slot
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (cx - 1.5f, trackTop - 3.0f, 3.0f, trackH + 6.0f, 1.5f);

        // the scale on the left: 0 dB stands out, a number where there is room, a short tick every 3 dB in between
        const float edge = cx - capW * 0.5f - 3.0f;
        float lastNumber = -100.0f;
        g.setFont (font (9.5f, true));
        for (int d : { 6, 0, -6, -12, -18, -24, -40, -60 })
        {
            const float ty = yFor ((float) d);
            g.setColour (d == 0 ? col::text.withAlpha (0.85f) : col::textFaint);
            g.fillRect (edge - (d == 0 ? 7.0f : 5.0f), ty - 0.5f, d == 0 ? 7.0f : 5.0f, 1.0f);
            if (ty - lastNumber < 12.0f) continue;
            lastNumber = ty;
            g.setColour (d == 0 ? col::text.withAlpha (0.85f) : col::textDim.withAlpha (0.8f));
            g.drawText (d > 0 ? "+" + juce::String (d) : juce::String (std::abs (d)),
                        juce::Rectangle<float> (edge - 25.0f, ty - 6.0f, 16.0f, 12.0f), juce::Justification::centredRight, false);
        }
        g.setColour (col::textFaint.withAlpha (0.55f));
        for (float d : { 3.0f, -3.0f, -9.0f, -15.0f, -21.0f })
            g.fillRect (edge - 3.0f, yFor (d) - 0.5f, 3.0f, 1.0f);

        // cap: one plain light shape with its line in the middle (the strip's colour)
        const float y = yFor (db);
        const auto cap = juce::Rectangle<float> (cx - capW * 0.5f, y - capH * 0.5f, capW, capH);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (cap.translated (0.0f, 1.5f), ui::corner (4.0f));
        g.setColour (db <= -59.5f ? juce::Colour (0xff6d727a) : juce::Colour (0xffc6cad0));
        g.fillRoundedRectangle (cap, ui::corner (4.0f));
        g.setColour (accent.darker (0.35f));
        g.fillRect (cap.getX() + 3.0f, cap.getCentreY() - 1.0f, cap.getWidth() - 6.0f, 2.0f);
    }

    void mouseDown (const juce::MouseEvent&) override { startPos = dbToPos (db); }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float trackH = (float) getHeight() - capHeight();
        const float scale = e.mods.isShiftDown() ? 0.2f : 1.0f;
        const float p = startPos - (float) e.getDistanceFromDragStartY() / trackH * scale;
        setDb (snapUnity (posToDb (p)), true);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override { setDb (0.0f, true); }

    // (no wheel here: two fingers on the trackpad scroll the tracks, they never touch a level)

private:
    static float snapUnity (float d) { return std::abs (d) < 0.35f ? 0.0f : d; }

    bool mainOne = false;
    float db = 0.0f, startPos = 0.0f;
    juce::Colour accent = col::accent;
};

// On / off, like in the phone's settings.
class Switch : public juce::Component
{
public:
    std::function<void (bool)> onChange;
    void setOn (bool b) { if (on != b) { on = b; repaint(); } }
    bool isOn() const { return on; }
    void enablementChanged() override { repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto r = juce::Rectangle<float> (0.0f, 0.0f, 38.0f, 22.0f).withY (((float) getHeight() - 22.0f) * 0.5f);
        const float a = isEnabled() ? 1.0f : 0.35f;
        g.setColour ((on ? col::accent : solid (col::raised)).withMultipliedAlpha (a));
        g.fillRoundedRectangle (r, 11.0f);
        g.setColour ((on ? solid (col::bg) : col::textDim).withMultipliedAlpha (a));
        g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withPosition (on ? r.getRight() - 19.0f : r.getX() + 3.0f, r.getY() + 3.0f));
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! isEnabled() || ! getLocalBounds().contains (e.getPosition())) return;
        setOn (! on);
        if (onChange) onChange (on);
    }

private:
    bool on = false;
};

// A few choices side by side, one is on.
class Segmented : public juce::Component
{
public:
    Segmented (juce::StringArray names) : items (std::move (names)) {}
    std::function<void (int)> onChange;
    void setSelected (int i) { if (selected != i) { selected = i; repaint(); } }
    void paint (juce::Graphics& g) override
    {
        g.setColour (solid (col::panelHi));
        g.fillRoundedRectangle (getLocalBounds().toFloat(), corner (7.0f));
        for (int i = 0; i < items.size(); ++i)
        {
            const auto r = cell (i);
            if (i == selected)
            {
                g.setColour (col::accent.withAlpha (0.22f));
                g.fillRoundedRectangle (r.reduced (2.0f), corner (6.0f));
            }
            g.setColour (i == selected ? col::accent : col::textDim);
            g.setFont (font (13.0f, i == selected));
            if (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), items[i]) > r.getWidth() - 6.0f) g.drawFittedText (items[i], r.reduced (3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.75f);
            else g.drawText (items[i], r, juce::Justification::centred, true);
        }
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < items.size(); ++i)
            if (cell (i).contains (e.position) && i != selected)
            {
                setSelected (i);
                if (onChange) onChange (i);
                return;
            }
    }

private:
    juce::Rectangle<float> cell (int i) const
    {
        const float w = (float) getWidth() / (float) juce::jmax (1, items.size());
        return { (float) i * w, 0.0f, w, (float) getHeight() };
    }
    juce::StringArray items;
    int selected = -1;
};

juce::Image appIcon (Skin, int size, bool glassy = true); // the app's icon in this skin. glassy: with the glass edge macOS
                                                            // gives to the icons of the files, but not to those set while running

inline juce::String dbText (float db)
{
    if (db <= -59.5f)
        return juce::String (juce::CharPointer_UTF8 ("-\xe2\x88\x9e"));
    return ((db > 0.05f ? "+" : "") + juce::String (db, 1)).replaceCharacter ('.', ',');
}
} // namespace ui
