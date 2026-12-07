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
    setColour (juce::PopupMenu::backgroundColourId, solid (col::panelHi));
    setColour (juce::PopupMenu::highlightedBackgroundColourId, col::accent.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, col::text);
    setColour (juce::PopupMenu::headerTextColourId, col::accent);
    setColour (juce::AlertWindow::backgroundColourId, solid (col::panel));
    setColour (juce::TextEditor::backgroundColourId, solid (col::panelHi));
    setColour (juce::TextEditor::outlineColourId, solid (col::line));
    setColour (juce::TextEditor::focusedOutlineColourId, col::accent);
    setColour (juce::ComboBox::backgroundColourId, solid (col::panelHi));
    setColour (juce::ComboBox::outlineColourId, solid (col::line));
    setColour (juce::ListBox::backgroundColourId, solid (col::panel));
    setColour (juce::ScrollBar::thumbColourId, solid (col::raised));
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
