#include "Ui.h"

// The icon: an S made of the blocks of a sequence, one after the other, the one in the middle playing.
// The same drawing in every skin, in its own colours.
namespace ui
{
namespace
{
constexpr float rowL = 360.0f, midL = 365.0f, radius = 97.0f;
const float arcL = juce::MathConstants<float>::pi * radius;
const float total = 2.0f * rowL + midL + 2.0f * arcL;

juce::Point<float> along (float s) // the middle line of the S, on 1024 x 1024; the second half mirrors the first
{
    if (s > total * 0.5f) { const auto p = along (total - s); return { 1024.0f - p.x, 1024.0f - p.y }; }
    if (s < rowL) return { 689.5f - s, 318.0f };
    s -= rowL;
    if (s < arcL) { const float a = s / radius; return { 329.5f - radius * std::sin (a), 415.0f - radius * std::cos (a) }; }
    return { 329.5f + (s - arcL), 512.0f };
}
}

juce::Image appIcon (Skin skin, int size, bool glassy)
{
    juce::Image image (juce::Image::ARGB, size, size, true);
    juce::Graphics g (image);
    g.addTransform (juce::AffineTransform::scale ((float) size / 1024.0f));
    using C = juce::Colour;
    const juce::Rectangle<float> tile (100.0f, 100.0f, 824.0f, 824.0f);
    juce::Path shape;
    shape.addRoundedRectangle (tile, 185.0f);

    C top (0xff20242c), bottom (0xff14161a), rim = juce::Colours::white.withAlpha (0.10f);
    C blocks[5] = { C (0xff3fb3a3), C (0xff7a67dd), C (0xff62a8e8), C (0xffe0913f), C (0xffd05c82) };
    bool square = false, lights = false;
    switch (skin)
    {
        case Skin::Sequenze: break;
        case Skin::Ableton:
            top = bottom = C (0xff2c2c2c);
            for (auto& b : blocks) b = C (0xffb9b9b9);
            blocks[2] = C (0xffffa53a);
            square = true;
            break;
        case Skin::Equilibrio:
            top = bottom = C (0xff16181d);
            for (auto& b : blocks) b = C (0xffe6eaf1);
            blocks[2] = C (0xff7ee2b8);
            lights = true;
            break;
        case Skin::EquilibrioV2:
            top = bottom = C (0xff111317);
            for (auto& b : blocks) b = C (0xff7ee2b8);
            blocks[2] = C (0xffeef1f6);
            lights = true;
            break;
        case Skin::Orologio:
            top = bottom = C (0xff000000);
            for (auto& b : blocks) b = C (0xfff4f3ef);
            blocks[2] = C (0xfff2cc3a);
            rim = juce::Colours::white.withAlpha (0.16f);
            break;
    }
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (shape);
        const float see = glassy ? 0.86f : 1.0f; // a little of the Dock shows through
        g.setGradientFill (juce::ColourGradient (top.withAlpha (see), 0.0f, 100.0f, bottom.withAlpha (see), 0.0f, 924.0f, false));
        g.fillAll();
        if (lights)
        {
            const float a = skin == Skin::EquilibrioV2 ? 0.55f : 0.40f;
            g.setGradientFill (juce::ColourGradient (glowWarm.withAlpha (a), 640.0f, 110.0f, glowWarm.withAlpha (0.0f), 640.0f, 640.0f, true));
            g.fillAll();
            g.setGradientFill (juce::ColourGradient (glowCool.withAlpha (a), 190.0f, 880.0f, glowCool.withAlpha (0.0f), 190.0f, 300.0f, true));
            g.fillAll();
        }
    }
    if (glassy)
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (shape);
        // light from above through black glass: a faint veil on the upper half, a glow just inside the edge, a bright rim
        const auto w = juce::Colours::white;
        g.setGradientFill (juce::ColourGradient (w.withAlpha (0.13f), 0.0f, 100.0f, w.withAlpha (0.0f), 0.0f, 560.0f, false));
        g.fillAll();
        for (const auto& [width, a] : { std::pair<float, float> { 64.0f, 0.030f }, { 40.0f, 0.040f }, { 22.0f, 0.055f } })
        {
            g.setColour (w.withAlpha (a));
            g.strokePath (shape, juce::PathStrokeType (width));
        }
        juce::ColourGradient edge (w.withAlpha (0.75f), 260.0f, 100.0f, w.withAlpha (0.55f), 764.0f, 924.0f, false);
        edge.addColour (0.32, w.withAlpha (0.22f));
        edge.addColour (0.68, w.withAlpha (0.16f));
        g.setGradientFill (edge);
        g.strokePath (shape, juce::PathStrokeType (15.0f)); // half of it is outside the clip
    }
    else
    {
        g.setColour (rim);
        g.strokePath (shape, juce::PathStrokeType (6.0f));
    }

    // five blocks, the same gap everywhere; turned upside down it is the same S
    const float gap = square ? 26.0f : 126.0f, cap = square ? 50.0f : 0.0f; // (round ends reach 50 past the line)
    const float a1 = 95.0f + cap, half = total * 0.5f, m = 51.0f + cap;
    const std::pair<float, float> parts[5] = { { -cap, a1 }, { a1 + gap, half - m - gap }, { half - m, half + m },
                                               { half + m + gap, total - a1 - gap }, { total - a1, total + cap } };
    for (int i = 0; i < 5; ++i)
    {
        juce::Path p;
        const auto [from, to] = parts[i];
        auto at = [] (float s) { return s < 0.0f ? along (0.0f).translated (-s, 0.0f) : s > total ? along (total).translated (total - s, 0.0f) : along (s); };
        p.startNewSubPath (at (from));
        for (float s = from + 4.0f; s < to; s += 4.0f) p.lineTo (at (s));
        p.lineTo (at (to));
        const auto box = p.getBounds();
        if (glassy) g.setGradientFill (juce::ColourGradient (blocks[i].brighter (0.10f), 0.0f, box.getY() - 50.0f, blocks[i].darker (0.10f), 0.0f, box.getBottom() + 50.0f, false));
        else g.setColour (blocks[i]);
        g.strokePath (p, juce::PathStrokeType (100.0f, juce::PathStrokeType::mitered, square ? juce::PathStrokeType::butt : juce::PathStrokeType::rounded));
    }
    return image;
}
}
