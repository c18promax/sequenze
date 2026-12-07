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
juce::Typeface::Ptr mono()     { static auto t = load (BinaryData::IBMPlexMonoSemiBold_ttf, BinaryData::IBMPlexMonoSemiBold_ttfSize); return t; }
} // namespace fonts

LookAndFeel::LookAndFeel()
{
    refreshColours();
}

void LookAndFeel::refreshColours()
{
    setColourScheme ({ col::panel, col::bg, col::panelHi, col::line, col::text, col::accent,
                       col::bg, col::raised, col::text });
    setColour (juce::PopupMenu::backgroundColourId, col::panelHi);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, col::accent.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, col::text);
    setColour (juce::PopupMenu::headerTextColourId, col::accent);
    setColour (juce::AlertWindow::backgroundColourId, col::panel);
    setColour (juce::TextEditor::backgroundColourId, col::panelHi);
    setColour (juce::TextEditor::outlineColourId, col::line);
    setColour (juce::TextEditor::focusedOutlineColourId, col::accent);
    setColour (juce::ComboBox::backgroundColourId, col::panelHi);
    setColour (juce::ComboBox::outlineColourId, col::line);
    setColour (juce::ListBox::backgroundColourId, col::panel);
    setColour (juce::ScrollBar::thumbColourId, col::raised);
}

juce::Typeface::Ptr LookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    const auto name = f.getTypefaceName();
    if (name == juce::Font::getDefaultMonospacedFontName())
        return fonts::mono();
    if (currentSkin == Skin::Ableton && name == juce::Font::getDefaultSansSerifFontName())
        return juce::LookAndFeel_V4::getTypefaceForFont (f); // the Ableton skin: the system's own font
    if (name == juce::Font::getDefaultSansSerifFontName() || name == juce::Font::getDefaultSerifFontName())
        return f.isBold() ? fonts::semiBold() : fonts::medium();
    return juce::LookAndFeel_V4::getTypefaceForFont (f);
}
} // namespace ui
