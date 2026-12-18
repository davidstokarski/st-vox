#include "Style.h"

namespace stvox::style
{

void applyTheme()
{
    auto& t = st::Theme::get();
    t.bg0 = juce::Colour (0xff070708);
    t.bg1 = juce::Colour (0xff0d0d0f);
    t.bg2 = juce::Colour (0xff17171a);
    t.bg3 = juce::Colour (0xff222226);
    t.bg4 = juce::Colour (0xff303036);
    t.stroke = juce::Colour (0xff2e2e33);
    t.strokeSoft = juce::Colour (0xff1c1c1f);
    t.highlight = juce::Colour (0x12ffffff);
    t.displayTop = juce::Colour (0xff121214);
    t.displayGlow = juce::Colour (0xff8c3a55);   // rose light, used sparingly
    t.glassPanel = juce::Colour (0xe61a1a1d);
    t.knobLight = juce::Colour (0xffc0bfc4);
    t.knobDark = juce::Colour (0xff6b6a70);
    t.buttonTop = juce::Colour (0xff59585e);
    t.buttonBottom = juce::Colour (0xff3f3e44);
    t.text = juce::Colour (0xfff3f2f4);
    t.textDim = juce::Colour (0xffacabb0);
    t.textFaint = juce::Colour (0xff747379);
    t.accent = juce::Colour (0xffff6f91);        // rose
    t.accent2 = juce::Colour (0xffffb3c7);       // blush
    t.spectrum = juce::Colour (0xffb9b8be);
    t.curve = juce::Colour (0xfff6f4f7);
    t.danger = juce::Colour (0xffff5a5a);
    t.positive = juce::Colour (0xff7fe0a4);
    t.warning = juce::Colour (0xffffcf7a);
}

juce::Colour controlColour() { return juce::Colour (0xffdddce2); }

juce::Colour moduleColour (Module m)
{
    switch (m)
    {
        case Module::tune:       return juce::Colour (0xffffd25e);   // sun
        case Module::gate:       return juce::Colour (0xff9ad6f5);   // ice
        case Module::shape:      return juce::Colour (0xff7ddf9c);   // leaf
        case Module::deEsser:    return juce::Colour (0xffb794ff);   // violet
        case Module::eq:         return juce::Colour (0xff5fa0ff);   // blue
        case Module::compressor: return juce::Colour (0xffff9f55);   // amber
        case Module::saturation: return juce::Colour (0xffff5d58);   // red
        case Module::count:
        default:                 return st::Theme::get().accent;
    }
}

juce::Colour leadColour()      { return juce::Colour (0xffff6f91); }
juce::Colour reductionColour() { return juce::Colour (0xffff8a4a); }

juce::Colour pairColour (int pair)
{
    static const juce::uint32 colours[] = { 0xff7ddf9c, 0xffb794ff, 0xffffa763, 0xff6fd3ec };
    return juce::Colour (colours[juce::jlimit (0, 3, pair)]);
}

juce::Colour delayColour()   { return juce::Colour (0xff7fe3c4); }
juce::Colour reverbColour()  { return juce::Colour (0xff74b4ff); }
juce::Colour modColour()     { return juce::Colour (0xffb794ff); }
juce::Colour doublerColour() { return juce::Colour (0xffffd25e); }

//==============================================================================
void paintBackdrop (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto& t = st::Theme::get();
    juce::ColourGradient base (t.bg1, r.getCentreX(), r.getY(), t.displayTop, r.getCentreX(), r.getBottom(), false);
    base.addColour (0.35, t.bg0);
    g.setGradientFill (base);
    g.fillRect (r);

    auto pool = [&] (juce::Point<float> c, float radius, juce::Colour col, float alpha)
    {
        g.setGradientFill (juce::ColourGradient (col.withAlpha (alpha), c.x, c.y, col.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (r);
    };
    pool ({ r.getCentreX(), r.getBottom() + r.getHeight() * 0.25f }, r.getWidth() * 0.6f, t.displayGlow, 0.10f);
    pool ({ r.getCentreX(), r.getY() - r.getHeight() * 0.1f }, r.getWidth() * 0.42f, juce::Colours::white, 0.035f);
}

void paintTray (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto& t = st::Theme::get();
    juce::Path bar;
    bar.addRoundedRectangle (r.getX() + 6.0f, r.getY(), r.getWidth() - 12.0f, r.getHeight() + 20.0f, 14.0f, 14.0f, true, true, false, false);
    g.setGradientFill (juce::ColourGradient (t.bg2.withAlpha (0.96f), 0.0f, r.getY(), t.bg0, 0.0f, r.getBottom(), false));
    g.fillPath (bar);
    st::paint::fadedLine (g, { r.getX() + 24.0f, r.getY() + 0.5f }, { r.getRight() - 24.0f, r.getY() + 0.5f },
                          juce::Colours::white.withAlpha (0.10f), 1.0f, 0.18f);
}

void paintCard (juce::Graphics& g, juce::Rectangle<float> box, float radius, juce::Colour tint, float lit)
{
    const auto& t = st::Theme::get();
    st::paint::softShadow (g, box, radius, 8.0f, 0.34f);
    g.setGradientFill (juce::ColourGradient (t.bg3.interpolatedWith (t.bg2, 0.45f - 0.2f * lit), 0.0f, box.getY(), t.bg2.interpolatedWith (t.bg1, 0.25f), 0.0f, box.getBottom(), false));
    g.fillRoundedRectangle (box, radius);
    g.setColour (juce::Colours::white.withAlpha (0.045f));
    g.drawRoundedRectangle (box.reduced (0.5f), radius - 0.5f, 1.0f);
    juce::ColourGradient edge (juce::Colours::white.withAlpha (0.0f), box.getX(), 0.0f, juce::Colours::white.withAlpha (0.0f), box.getRight(), 0.0f, false);
    edge.addColour (0.3, juce::Colours::white.withAlpha (0.12f));
    edge.addColour (0.7, juce::Colours::white.withAlpha (0.12f));
    g.setGradientFill (edge);
    g.fillRect (box.getX() + radius, box.getY() + 0.5f, box.getWidth() - 2.0f * radius, 1.0f);
    if (lit <= 0.01f) return;
    g.setGradientFill (juce::ColourGradient (tint.withAlpha (0.75f * lit), 0.0f, box.getY(), tint.withAlpha (0.18f * lit), 0.0f, box.getBottom(), false));
    g.drawRoundedRectangle (box.reduced (0.6f), radius - 0.5f, 1.3f);
}

void paintWell (juce::Graphics& g, juce::Rectangle<float> box, float radius)
{
    g.setColour (juce::Colours::black.withAlpha (0.46f));
    g.fillRoundedRectangle (box, radius);
    st::paint::fadedLine (g, { box.getX() + radius, box.getBottom() + 0.5f }, { box.getRight() - radius, box.getBottom() + 0.5f }, juce::Colours::white.withAlpha (0.07f), 1.0f, 0.2f);
}

void paintLabel (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just, bool bright)
{
    const auto& t = st::Theme::get();
    g.setFont (st::fonts::make (9.2f, st::fonts::Weight::semibold, 0.07f));
    g.setColour (bright ? t.text : t.textDim.withAlpha (0.85f));
    g.drawText (text.toUpperCase(), r, just, false);
}

} // namespace stvox::style
