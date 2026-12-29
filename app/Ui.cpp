#include "Ui.h"
#include "BinaryData.h"

namespace ui
{
namespace fonts
{
static juce::Typeface::Ptr load (const void* data, int size)
{
    return juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
}
juce::Typeface::Ptr medium()   { static auto t = load (BinaryData::BarlowSemiCondensedMedium_ttf, BinaryData::BarlowSemiCondensedMedium_ttfSize); return t; }
juce::Typeface::Ptr semiBold() { static auto t = load (BinaryData::BarlowSemiCondensedSemiBold_ttf, BinaryData::BarlowSemiCondensedSemiBold_ttfSize); return t; }
juce::Typeface::Ptr bold()     { static auto t = load (BinaryData::BarlowSemiCondensedBold_ttf, BinaryData::BarlowSemiCondensedBold_ttfSize); return t; }
juce::Typeface::Ptr interMedium()   { static auto t = load (BinaryData::InterMedium_ttf, BinaryData::InterMedium_ttfSize); return t; }
juce::Typeface::Ptr interSemiBold() { static auto t = load (BinaryData::InterSemiBold_ttf, BinaryData::InterSemiBold_ttfSize); return t; }
juce::Typeface::Ptr interBold()     { static auto t = load (BinaryData::InterBold_ttf, BinaryData::InterBold_ttfSize); return t; }
juce::Typeface::Ptr hankenMedium()   { static auto t = load (BinaryData::HankenGroteskMedium_ttf, BinaryData::HankenGroteskMedium_ttfSize); return t; }
juce::Typeface::Ptr hankenSemiBold() { static auto t = load (BinaryData::HankenGroteskSemiBold_ttf, BinaryData::HankenGroteskSemiBold_ttfSize); return t; }
juce::Typeface::Ptr hankenBold()     { static auto t = load (BinaryData::HankenGroteskBold_ttf, BinaryData::HankenGroteskBold_ttfSize); return t; }
juce::Typeface::Ptr mono()     { static auto t = load (BinaryData::IBMPlexMonoSemiBold_ttf, BinaryData::IBMPlexMonoSemiBold_ttfSize); return t; }
} // namespace fonts

// ---------------------------------------------------------------------------------------------
// The board's buttons: a dark pill or disc with a ring; what is on (and Play) full of the accent colour. Flat.
// ---------------------------------------------------------------------------------------------
static void drawShape (juce::Graphics& g, const char* svg, juce::Rectangle<float> box, float stroke) // drawn on 24 x 24
{
    auto p = juce::Drawable::parseSVGPath (svg);
    const auto t = juce::AffineTransform::scale (box.getWidth() / 24.0f).translated (box.getX(), box.getY());
    if (stroke > 0.0f) g.strokePath (p, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
    else g.fillPath (p, t);
}

void drawRepeat (juce::Graphics& g, juce::Rectangle<float> box)
{
    drawShape (g, "M17 3l4 4-4 4M3 11V9a2 2 0 0 1 2-2h16M7 21l-4-4 4-4M21 13v2a2 2 0 0 1-2 2H3", box, 2.0f);
}

void IconButton::paintBoard (juce::Graphics& g)
{
    const float dim = isEnabled() ? 1.0f : 0.35f;
    const auto r = getLocalBounds().toFloat();
    const float rad = juce::jmin (r.getWidth(), r.getHeight()) * 0.5f;
    const bool muted = ! followAccent && onColour == col::mute, lit = (mainOne || on) && ! bare;
    juce::Colour inkNow = bare ? (on ? col::accent : hover ? col::text : col::textDim) : col::text;
    if (lit)
    {
        auto fill = muted ? col::hot : keepColour || onColour == col::accent.brighter (0.6f) ? onColour : col::accent; // (brighter: the beat of the click alone)
        if (down) fill = fill.darker (0.12f); else if (hover) fill = fill.brighter (0.15f);
        g.setColour (fill.withMultipliedAlpha (dim));
        g.fillRoundedRectangle (r, rad);
        inkNow = ink();
    }
    else if (! bare)
    {
        if (! outlined || hover || down)
        {
            g.setColour ((down ? col::raised.brighter (0.1f) : hover ? col::raised : col::panelHi).withMultipliedAlpha (dim));
            g.fillRoundedRectangle (r, rad);
        }
        g.setColour (col::text.withAlpha (0.16f * dim)); // see-through: a solid grey turns yellowish over the blue glow
        g.drawRoundedRectangle (r.reduced (1.0f), rad - 1.0f, 2.0f);
    }
    g.setColour (inkNow.withMultipliedAlpha (dim));

    const auto c = r.getCentre();
    auto box = [&] (float size) { return juce::Rectangle<float> (size, size).withCentre (c); };
    const float k = juce::jmin (r.getWidth(), r.getHeight()) / 56.0f;
    switch (icon)
    {
        case Icon::Metronome: drawShape (g, "M9 3h6l3 18H6zM12 15l6-9M7 17h10", box (22.0f * k), 2.0f * k); return;
        case Icon::Rewind:    drawShape (g, "M6 5h2v14H6zM20 5v14L9 12z", box (22.0f * k), 0.0f); return;
        case Icon::Play:      drawShape (g, "M8 5v14l11-7z", box (22.0f * k), 0.0f); return;
        case Icon::Pause:     drawShape (g, "M7 5h3.5v14H7zM13.5 5H17v14h-3.5z", box (22.0f * k), 0.0f); return;
        case Icon::Stop:      drawShape (g, "M6 6h12v12H6z", box (22.0f * k), 0.0f); return;
        case Icon::Fade:      drawShape (g, "M3 6c7 0 9 12 18 12", box (24.0f * k), 2.0f * k); return;
        case Icon::Menu:      drawShape (g, "M4 7h16M4 12h16M4 17h16", box (22.0f * k), 2.0f * k); return;
        case Icon::None: case Icon::TriDown: case Icon::TriRight: case Icon::TriUp: break;
    }
    const auto f = px (fontSize, bare ? 600 : 700);
    g.setFont (f);
    if (icon == Icon::None)
    {
        if (alignLeft) g.drawText (text, r.reduced (bare ? 0.0f : 12.0f, 0.0f), juce::Justification::centredLeft, true);
        else drawShrunk (g, text, r.reduced (4.0f, 0.0f), fontSize, bare ? 600 : 700, juce::Justification::centred, 9.0f);
        return;
    }
    const float t = text.isEmpty() ? juce::jmax (3.5f, rad * 0.32f) : 4.0f, gapW = 5.0f;
    const float textW = text.isEmpty() ? 0.0f : juce::jmin (juce::GlyphArrangement::getStringWidth (f, text) + 1.0f, r.getWidth() - 2.0f * t - gapW);
    const float group = 2.0f * t + (text.isEmpty() ? 0.0f : gapW + textW);
    const float left = alignLeft ? 0.0f : c.x - group * 0.5f;
    const float tx = triAfter && text.isNotEmpty() ? left + textW + gapW + t : left + t;
    juce::Path tri;
    if (icon == Icon::TriDown) tri.addTriangle (tx - t, c.y - t * 0.6f, tx + t, c.y - t * 0.6f, tx, c.y + t * 0.8f);
    else if (icon == Icon::TriUp) tri.addTriangle (tx - t, c.y + t * 0.6f, tx + t, c.y + t * 0.6f, tx, c.y - t * 0.8f);
    else                       tri.addTriangle (tx - t * 0.6f, c.y - t, tx - t * 0.6f, c.y + t, tx + t * 0.8f, c.y);
    g.fillPath (tri);
    if (text.isNotEmpty())
        g.drawText (text, juce::Rectangle<float> (triAfter ? left : left + 2.0f * t + gapW, 0.0f, textW, r.getHeight()), juce::Justification::centredLeft, true);
}

LookAndFeel::LookAndFeel()
{
    refreshColours();
}

void LookAndFeel::refreshColours()
{
    setColourScheme ({ solid (col::panel), solid (col::bg), solid (col::panelHi), solid (col::line), col::text, col::accent,
                       solid (col::bg), solid (col::raised), col::text });
    setColour (juce::PopupMenu::backgroundColourId, solid (col::panelHi).withAlpha (0.99f)); // not opaque: round corners
    setColour (juce::PopupMenu::highlightedBackgroundColourId, col::accent.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, col::text);
    setColour (juce::PopupMenu::headerTextColourId, col::accent);
    setColour (juce::AlertWindow::backgroundColourId, solid (col::panel));
    setColour (juce::TextEditor::backgroundColourId, solid (col::panelHi));
    setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack); // flat fields: the fill is enough
    setColour (juce::TextEditor::focusedOutlineColourId, col::accent);
    setColour (juce::ComboBox::backgroundColourId, solid (col::panelHi));
    setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::arrowColourId, col::textDim);
    setColour (juce::ListBox::backgroundColourId, solid (col::panel));
    setColour (juce::ScrollBar::thumbColourId, solid (col::raised));
    setColour (juce::TooltipWindow::backgroundColourId, solid (col::raised));
    setColour (juce::TooltipWindow::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TooltipWindow::textColourId, col::text);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox& box)
{
    if (board() && isTitle (box))
    {
        const float tw = juce::jmin ((float) w - 14.0f, juce::GlyphArrangement::getStringWidth (getComboBoxFont (box), box.getText().isEmpty() ? box.getTextWhenNothingSelected() : box.getText()));
        const float x = tw + 9.0f, y = (float) h * 0.5f, t = 4.0f;
        juce::Path p;
        p.addTriangle (x - t, y - t * 0.6f, x + t, y - t * 0.6f, x, y + t * 0.8f);
        g.setColour (col::text.withMultipliedAlpha (box.isEnabled() ? 1.0f : 0.4f));
        g.fillPath (p);
        return;
    }
    // flat, with a small triangle like the other buttons that open a list
    const float a = box.isEnabled() ? 1.0f : 0.4f;
    const auto fill = box.findColour (juce::ComboBox::backgroundColourId);
    if (! fill.isTransparent())
    {
        g.setColour ((box.isMouseOver (true) ? fill.brighter (0.06f) : fill).withMultipliedAlpha (a));
        g.fillRoundedRectangle (0.0f, 0.0f, (float) w, (float) h, corner (7.0f));
    }
    const float t = 3.5f, x = (float) w - juce::jmin (14.0f, (float) w * 0.18f), y = (float) h * 0.5f;
    juce::Path p;
    p.addTriangle (x - t, y - t * 0.55f, x + t, y - t * 0.55f, x, y + t * 0.75f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId).withMultipliedAlpha (a));
    g.fillPath (p);
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    if (board() && isTitle (box))
    {
        label.setBorderSize ({ 0, 0, 0, 0 });
        label.setBounds (0, 0, box.getWidth() - 14, box.getHeight());
        label.setFont (getComboBoxFont (box));
        return;
    }
    label.setBorderSize ({ 1, 5, 1, 5 });
    label.setBounds (4, 1, box.getWidth() - (box.getWidth() < 90 ? 18 : 28), box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
}

void LookAndFeel::fillTextEditorBackground (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    // rounded like the boxes; the corners show the page behind
    if (auto* p = e.getParentComponent(); p != nullptr && e.isOpaque() && corner (7.0f) > 0.0f)
        g.fillAll (solid (p->findParentComponentOfClass<juce::AlertWindow>() != nullptr || dynamic_cast<juce::AlertWindow*> (p) != nullptr ? col::panel : col::bg));
    g.setColour (e.findColour (juce::TextEditor::backgroundColourId).withMultipliedAlpha (e.isEnabled() ? 1.0f : 0.5f));
    g.fillRoundedRectangle (0.0f, 0.0f, (float) w, (float) h, corner (7.0f));
}

void LookAndFeel::drawTextEditorOutline (juce::Graphics& g, int w, int h, juce::TextEditor& e)
{
    if (! e.hasKeyboardFocus (true) || e.isReadOnly()) return;
    g.setColour (col::accent.withAlpha (0.8f));
    g.drawRoundedRectangle (juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h).reduced (0.75f), corner (7.0f), 1.5f);
}

// Lists that open: a round card, roomy rows, the chosen one in the accent colour with its tick.
void LookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int w, int h)
{
    const auto fill = solid (col::panelHi).brighter (0.04f);
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) w, (float) h);
    if (! juce::Desktop::canUseSemiTransparentWindows()) g.fillAll (fill);
    g.setColour (fill);
    g.fillRoundedRectangle (r, corner (10.0f));
    g.setColour (col::text.withAlpha (0.10f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner (10.0f), 1.0f);
}

int LookAndFeel::getMenuWindowFlags()
{
   #if JUCE_WINDOWS
    return 0; // the system's shadow there is square
   #else
    return juce::ComponentPeer::windowHasDropShadow;
   #endif
}

void LookAndFeel::getIdealPopupMenuItemSize (const juce::String& text, bool isSeparator, int standardHeight, int& w, int& h)
{
    if (isSeparator) { w = 50; h = 9; return; }
    h = juce::jlimit (30, 34, standardHeight);
    w = juce::GlyphArrangement::getStringWidthInt (getPopupMenuFont(), text) + 58;
}

void LookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive, bool isHighlighted, bool isTicked,
                                     bool hasSubMenu, const juce::String& text, const juce::String& shortcut, const juce::Drawable* icon, const juce::Colour* textColour)
{
    auto r = area.toFloat().reduced (6.0f, 0.0f);
    if (isSeparator)
    {
        g.setColour (col::text.withAlpha (0.10f));
        g.fillRect (r.withSizeKeepingCentre (r.getWidth() - 12.0f, 1.0f));
        return;
    }
    if (isHighlighted && isActive)
    {
        g.setColour (col::text.withAlpha (0.10f));
        g.fillRoundedRectangle (r.reduced (0.0f, 1.0f), corner (7.0f));
    }
    const float a = isActive ? 1.0f : 0.4f;
    const auto colour = isTicked && icon == nullptr ? col::accent : textColour != nullptr ? *textColour : col::text;
    r = r.reduced (10.0f, 0.0f);

    // the tick (or the arrow of a submenu) on the right, so that every name starts at the same place
    auto right = r.removeFromRight (16.0f);
    if (isTicked || hasSubMenu)
    {
        const auto c = right.withSizeKeepingCentre (hasSubMenu ? 5.0f : 11.0f, hasSubMenu ? 9.0f : 8.0f);
        juce::Path p;
        if (hasSubMenu) { p.startNewSubPath (c.getTopLeft()); p.lineTo (c.getRight(), c.getCentreY()); p.lineTo (c.getBottomLeft()); }
        else { p.startNewSubPath (c.getX(), c.getCentreY()); p.lineTo (c.getX() + c.getWidth() * 0.36f, c.getBottom()); p.lineTo (c.getTopRight()); }
        g.setColour ((hasSubMenu ? col::textDim : col::accent).withMultipliedAlpha (a));
        g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    r.removeFromRight (8.0f);
    if (icon != nullptr)
    {
        icon->drawWithin (g, r.removeFromLeft (22.0f), juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize, a);
        r.removeFromLeft (8.0f);
    }
    if (shortcut.isNotEmpty())
    {
        g.setFont (font (12.5f));
        g.setColour (col::textDim.withMultipliedAlpha (a));
        g.drawText (shortcut, r.removeFromRight ((float) juce::GlyphArrangement::getStringWidthInt (g.getCurrentFont(), shortcut) + 4.0f), juce::Justification::centredRight, false);
        r.removeFromRight (6.0f);
    }
    g.setFont (getPopupMenuFont());
    g.setColour (colour.withMultipliedAlpha (a));
    g.drawFittedText (text, r.toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}

void LookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g, const juce::Rectangle<int>& area, const juce::String& name)
{
    g.setFont (font (12.5f, true));
    g.setColour (col::textDim);
    g.drawFittedText (name, area.withTrimmedLeft (10), juce::Justification::centredLeft, 1); // in line with the items
}

// ---------------------------------------------------------------------------------------------
// Questions
// ---------------------------------------------------------------------------------------------
Dialog::Dialog (const juce::String& title, const juce::String& m, juce::Component* o)
    : juce::AlertWindow (title, m, juce::MessageBoxIconType::NoIcon, o), message (m), over (o)
{
    setOpaque (false); // round corners
}

void Dialog::addTextEditor (const juce::String& name, const juce::String& contents, const juce::String& label)
{
    juce::AlertWindow::addTextEditor (name, contents);
    auto* e = getTextEditor (name);
    e->setIndents (10, 0);
    e->setJustification (juce::Justification::centredLeft);
    rows.push_back ({ e, label });
}

void Dialog::addComboBox (const juce::String& name, const juce::StringArray& items, const juce::String& label)
{
    juce::AlertWindow::addComboBox (name, items);
    rows.push_back ({ getComboBoxComponent (name), label });
}

void Dialog::addCustomComponent (juce::Component* c)
{
    juce::AlertWindow::addCustomComponent (c);
    rows.push_back ({ c, {} });
}

void Dialog::visibilityChanged()
{
    juce::AlertWindow::visibilityChanged();
    if (isVisible()) arrange();
}

static juce::TextLayout wrapped (const juce::String& text, const juce::Font& f, juce::Colour c, float width)
{
    juce::AttributedString a;
    a.append (text, f, c);
    a.setJustification (juce::Justification::centredTop);
    a.setLineSpacing (3.0f);
    juce::TextLayout t;
    t.createLayout (a, width);
    return t;
}

void Dialog::arrange()
{
    bool labels = false;
    for (const auto& r : rows) labels |= r.label.isNotEmpty();
    const int n = getNumButtons();
    const int w = labels ? 440 : n > 2 ? 430 : 360, inner = w - 2 * edge;
    titleH = juce::roundToInt (std::ceil (wrapped (getName(), heavy (18.0f), col::text, (float) inner).getHeight()));
    messageH = message.trim().isEmpty() ? 0 : juce::roundToInt (std::ceil (wrapped (message, font (14.5f), col::textDim, (float) inner).getHeight()));

    int y = edge + titleH + (messageH > 0 ? 10 + messageH : 0) + 20;
    for (const auto& r : rows)
    {
        const int left = edge + (labels ? labelW : 0);
        const bool field = dynamic_cast<juce::TextEditor*> (r.c) != nullptr || dynamic_cast<juce::ComboBox*> (r.c) != nullptr;
        r.c->setBounds (left, y, w - edge - left, field ? 34 : r.c->getHeight());
        y += r.c->getHeight() + 8;
    }
    if (! rows.empty()) y += 12;

    // the first button given is the thing to do: on the right
    const int gap = 8, each = n > 0 ? (inner - (n - 1) * gap) / n : 0;
    const bool numbered = n == 3 && getButton (0)->getButtonText().startsWith ("Tieni"); // 1, 2: in their order
    for (int i = 0; i < n; ++i)
    {
        const int place = numbered && i < 2 ? 1 - i : i; // 0 = at the right end
        getButton (i)->setBounds (n == 1 ? edge : w - edge - each - place * (each + gap), y, each, 40);
        getButton (i)->setExplicitFocusOrder (10 + i);
    }
    // where the keyboard starts: the first field; else what Enter should do, which is never to delete
    if (! rows.empty()) for (size_t i = 0; i < rows.size(); ++i) rows[i].c->setExplicitFocusOrder ((int) i + 1);
    else if (n > 0)
    {
        const auto first = getButton (0)->getButtonText();
        getButton (first.startsWith ("Elimina") || numbered ? n - 1 : 0)->setExplicitFocusOrder (1);
    }
    const int h = y + 40 + edge;

    auto* top = over != nullptr ? over->getTopLevelComponent() : nullptr;
    if (top != nullptr) setBounds (juce::Rectangle<int> (w, h).withCentre (top->getScreenBounds().getCentre()));
    else centreWithSize (w, h);
    repaint();
}

void Dialog::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    const auto fill = solid (col::panel);
    if (! juce::Desktop::canUseSemiTransparentWindows()) g.fillAll (fill);
    g.setColour (fill);
    g.fillRoundedRectangle (r, corner (12.0f));
    g.setColour (col::text.withAlpha (0.10f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner (12.0f), 1.0f);

    auto area = getLocalBounds().reduced (edge).toFloat();
    wrapped (getName(), heavy (18.0f), col::text, area.getWidth()).draw (g, area.removeFromTop ((float) titleH));
    if (messageH > 0)
    {
        area.removeFromTop (10.0f);
        wrapped (message, font (14.5f), col::textDim, area.getWidth()).draw (g, area.removeFromTop ((float) messageH));
    }
    g.setColour (col::textDim);
    g.setFont (font (14.0f));
    for (const auto& row : rows)
        g.drawText (row.label, edge, row.c->getY(), labelW - 8, row.c->getHeight(), juce::Justification::centredLeft, true);
}

juce::AlertWindow* LookAndFeel::createAlertWindow (const juce::String& title, const juce::String& message, const juce::String& b1, const juce::String& b2,
                                                   const juce::String& b3, juce::MessageBoxIconType, int n, juce::Component* associated)
{
    auto* d = new Dialog (title, message, associated);
    const juce::KeyPress enter (juce::KeyPress::returnKey), esc (juce::KeyPress::escapeKey);
    if (n <= 1) d->addButton (b1, 0, enter, esc);
    else if (n == 2) { d->addButton (b1, 1, enter); d->addButton (b2, 0, esc); }
    else { d->addButton (b1, 1); d->addButton (b2, 2); d->addButton (b3, 0, esc); } // three ways: none by accident
    return d;
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool isOver, bool isDown)
{
    const auto t = b.getButtonText();
    const auto* d = dynamic_cast<Dialog*> (b.getParentComponent());
    const bool remove = t.startsWith ("Elimina") || t.startsWith ("Rimuovi");
    const bool main = d != nullptr && d->getNumButtons() > 1 && d->getButton (0) == &b && ! t.startsWith ("Tieni");
    auto fill = remove ? col::hot : main ? col::accent : solid (col::raised);
    if (isDown) fill = fill.darker (0.15f);
    else if (isOver) fill = fill.brighter (0.12f);
    g.setColour (fill);
    g.fillRoundedRectangle (b.getLocalBounds().toFloat(), corner (7.0f));
    if (b.hasKeyboardFocus (false))
    {
        g.setColour (col::text.withAlpha (0.7f));
        g.drawRoundedRectangle (b.getLocalBounds().toFloat().reduced (1.0f), corner (7.0f), 1.5f);
    }
    const auto ink = remove || main ? solid (col::bg) : col::text;
    b.setColour (juce::TextButton::textColourOffId, ink);
    b.setColour (juce::TextButton::textColourOnId, ink);
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    const auto name = f.getTypefaceName();
    if (name == juce::Font::getDefaultMonospacedFontName())
        return fonts::mono();
    if (currentSkin == Skin::Orologio && (name == juce::Font::getDefaultSansSerifFontName() || name == juce::Font::getDefaultSerifFontName()))
        return f.isBold() ? fonts::hankenSemiBold() : fonts::hankenMedium();
    if (interSkin() && (name == juce::Font::getDefaultSansSerifFontName() || name == juce::Font::getDefaultSerifFontName()))
        return f.isBold() ? fonts::interSemiBold() : fonts::interMedium();
    if (name == juce::Font::getDefaultSansSerifFontName() || name == juce::Font::getDefaultSerifFontName())
        return f.isBold() ? fonts::semiBold() : fonts::medium();
    return juce::LookAndFeel_V4::getTypefaceForFont (f);
}

juce::Image coverLight (const juce::Image& cover, int w, int h, juce::Colour base)
{
    // the middle of the cover, in the window's proportions, on a coarse grid (linear light, or bright spots go grey)
    constexpr int gw = 64;
    const int gh = juce::jlimit (8, 128, juce::roundToInt (gw * (float) h / (float) juce::jmax (1, w)));
    juce::Image small (juce::Image::RGB, gw, gh, true);
    {
        juce::Graphics g (small);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (cover.convertedToFormat (juce::Image::RGB).rescaled (gw, gw, juce::Graphics::highResamplingQuality), 0, 0, gw, gh, 0, juce::jmax (0, (gw - gh) / 2), gw, juce::jmin (gw, gh));
    }
    using Rgb = std::array<float, 3>;
    std::vector<Rgb> px ((size_t) (gw * gh)), tmp (px.size());
    for (int y = 0; y < gh; ++y)
        for (int x = 0; x < gw; ++x)
        {
            const auto c = small.getPixelAt (x, y);
            px[(size_t) (y * gw + x)] = { std::pow (c.getFloatRed(), 2.2f), std::pow (c.getFloatGreen(), 2.2f), std::pow (c.getFloatBlue(), 2.2f) };
        }
    constexpr int reach = 9;
    float weight[2 * reach + 1];
    float total = 0.0f;
    for (int k = -reach; k <= reach; ++k) total += weight[k + reach] = std::exp (-(float) (k * k) / (2.0f * 3.6f * 3.6f));
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int y = 0; y < gh; ++y)
            for (int x = 0; x < gw; ++x)
            {
                Rgb sum {};
                for (int k = -reach; k <= reach; ++k)
                {
                    const int sx = pass == 0 ? juce::jlimit (0, gw - 1, x + k) : x, sy = pass == 0 ? y : juce::jlimit (0, gh - 1, y + k);
                    for (int c = 0; c < 3; ++c) sum[(size_t) c] += weight[k + reach] * px[(size_t) (sy * gw + sx)][(size_t) c];
                }
                for (auto& v : sum) v /= total;
                tmp[(size_t) (y * gw + x)] = sum;
            }
        px.swap (tmp);
    }
    // more colour, then the brightest spot where the grey writing can still be read
    float top = 1.0e-4f;
    auto lum = [] (const Rgb& p) { return 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; };
    for (auto& p : px)
    {
        const float l = lum (p);
        for (auto& v : p) v = juce::jmax (0.0f, l + (v - l) * 1.5f);
        top = juce::jmax (top, lum (p));
    }
    const float gain = juce::jmin (3.0f, 0.027f / top);
    const Rgb b { std::pow (base.getFloatRed(), 2.2f), std::pow (base.getFloatGreen(), 2.2f), std::pow (base.getFloatBlue(), 2.2f) };
    for (auto& p : px)
        for (size_t c = 0; c < 3; ++c) p[c] = std::pow (juce::jmin (1.0f, p[c] * gain + b[c] * 0.6f), 1.0f / 2.2f) * 255.0f;

    const int ow = juce::jmax (1, w / 4), oh = juce::jmax (1, h / 4);
    juce::Image out (juce::Image::RGB, ow, oh, false);
    juce::Image::BitmapData data (out, juce::Image::BitmapData::writeOnly);
    juce::Random grain (1);
    for (int y = 0; y < oh; ++y)
    {
        const float fy = juce::jlimit (0.0f, (float) (gh - 1), ((float) y + 0.5f) * (float) gh / (float) oh - 0.5f);
        const int y0 = juce::jmin ((int) fy, gh - 2);
        const float ty = fy - (float) y0;
        for (int x = 0; x < ow; ++x)
        {
            const float fx = juce::jlimit (0.0f, (float) (gw - 1), ((float) x + 0.5f) * (float) gw / (float) ow - 0.5f);
            const int x0 = juce::jmin ((int) fx, gw - 2);
            const float tx = fx - (float) x0, n = grain.nextFloat();
            juce::uint8 v[3];
            for (size_t c = 0; c < 3; ++c)
            {
                const auto at = [&] (int gx, int gy) { return px[(size_t) (gy * gw + gx)][c]; };
                const float a = at (x0, y0) + (at (x0 + 1, y0) - at (x0, y0)) * tx, d = at (x0, y0 + 1) + (at (x0 + 1, y0 + 1) - at (x0, y0 + 1)) * tx;
                v[c] = (juce::uint8) juce::jlimit (0, 255, (int) (a + (d - a) * ty + n));
            }
            data.setPixelColour (x, y, juce::Colour (v[0], v[1], v[2]));
        }
    }
    return out;
}
} // namespace ui
