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
juce::Typeface::Ptr mono()     { static auto t = load (BinaryData::IBMPlexMonoSemiBold_ttf, BinaryData::IBMPlexMonoSemiBold_ttfSize); return t; }
} // namespace fonts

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
    w = juce::GlyphArrangement::getStringWidthInt (getPopupMenuFont(), text) + 76;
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
    g.drawFittedText (name, area.reduced (16, 0), juce::Justification::centredLeft, 1);
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    const auto name = f.getTypefaceName();
    if (name == juce::Font::getDefaultMonospacedFontName())
        return fonts::mono();
    if (interSkin() && (name == juce::Font::getDefaultSansSerifFontName() || name == juce::Font::getDefaultSerifFontName()))
        return f.isBold() ? fonts::interSemiBold() : fonts::interMedium();
    if (name == juce::Font::getDefaultSansSerifFontName() || name == juce::Font::getDefaultSerifFontName())
        return f.isBold() ? fonts::semiBold() : fonts::medium();
    return juce::LookAndFeel_V4::getTypefaceForFont (f);
}
} // namespace ui
