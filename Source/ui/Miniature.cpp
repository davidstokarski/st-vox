#include "Miniature.h"

namespace stvox
{

using style::Module;

Miniature::Miniature (StVoxProcessor& p, Module m) : proc (p), module (m), colour (style::moduleColour (m))
{
    setInterceptsMouseClicks (false, false);
}

void Miniature::tick (double dt, bool isLit)
{
    auto& e = proc.getEngine();
    lit = isLit;
    switch (module)
    {
        case Module::tune:
        {
            const bool voiced = e.tune.meterOut.load() > 1.0f;
            presence.setTarget (voiced ? 1.0f : 0.0f);
            if (voiced)
            {
                value.setTarget (juce::jlimit (-100.0f, 100.0f, e.tune.meterCents.load()));
                if (const int target = e.tune.meterTarget.load(); target > 0) note = noteName (target);
            }
            presence.tick (dt, voiced ? 30.0f : 3.0f);
            break;
        }
        case Module::gate:
            level.update (e.gate.meterLevelDb.load(), dt, 60.0f);
            value.setTarget (e.gate.meterOpen.load() ? 1.0f : 0.0f);
            break;
        case Module::deEsser:    value.setTarget (-e.ess.meterReductionDb.load()); break;
        case Module::compressor:
            value.setTarget (lit ? -e.comp.meterReductionDb.load() : 0.0f);
            for (int i = 0; i < 3; ++i) { bands[(size_t) i].setTarget (lit ? e.comp.bandGainDb (i) : 0.0f); bands[(size_t) i].tick (dt, 16.0f); }
            break;
        case Module::saturation:
            level.update (juce::Decibels::gainToDecibels (e.leadPeak.read(), -100.0f), dt);
            phase = std::fmod (phase + (float) dt * 0.35f, 1.0f);
            break;
        case Module::shape: value.setTarget (e.shape.isAnalysing() ? e.shape.progress() : 0.0f); break;
        case Module::eq:
        case Module::count:
        default: break;
    }
    value.tick (dt, value.target > value.current ? 28.0f : 9.0f);
    if ((clock += dt) >= 1.0 / 40.0) { clock = 0.0; repaint(); }
}

void Miniature::paint (juce::Graphics& g)
{
    // every module has the same frame: a dark well, with what it does to the level in the corner
    const auto r = getLocalBounds().toFloat();
    style::paintWell (g, r, 6.0f);
    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle (r, 6.0f);
    g.reduceClipRegion (clip);
    switch (module)
    {
        case Module::tune:       paintTune (g, r); break;
        case Module::gate:       paintGate (g, r); break;
        case Module::shape:      paintShape (g, r); break;
        case Module::deEsser:    paintEss (g, r); break;
        case Module::eq:         paintEq (g, r); break;
        case Module::compressor: paintComp (g, r); break;
        case Module::saturation: paintSaturation (g, r); break;
        case Module::count:
        default: break;
    }
    g.restoreState();
}

void Miniature::paintReduction (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto& t = st::Theme::get();
    drawValue (g, juce::String (-value.current, 1).replace ("-0.0", "0.0"), "dB", r.reduced (7.0f, 5.0f).withHeight (12.0f), 10.0f, juce::Justification::centredRight,
               (value.current > 0.1f ? t.text : t.textFaint).withMultipliedAlpha (life()));
}

//==============================================================================
void Miniature::paintTune (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto& t = st::Theme::get();
    const float p = presence.current * life();
    g.setFont (st::fonts::semibold (25.0f));
    g.setColour (t.text.withAlpha (0.22f + 0.78f * p));
    g.drawText (note.isEmpty() ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) : note, r.withHeight (34.0f).translated (0.0f, 11.0f), juce::Justification::centred, false);
    const int cents = juce::roundToInt (value.current);
    drawValue (g, (cents > 0 ? "+" : "") + juce::String (cents), "ct", r.reduced (7.0f, 5.0f).withHeight (12.0f), 10.0f, juce::Justification::centredRight, t.text.withAlpha (0.3f + 0.7f * p));

    // a ruler of cents with the correction on it
    const auto ruler = juce::Rectangle<float> (r.getWidth() - 22.0f, 16.0f).withCentre ({ r.getCentreX(), r.getBottom() - 18.0f });
    for (int i = -10; i <= 10; ++i)
    {
        const float x = ruler.getCentreX() + (float) i * 0.05f * ruler.getWidth(), h = i == 0 ? 13.0f : i % 5 == 0 ? 8.0f : 5.0f;
        g.setColour (juce::Colours::white.withAlpha (i == 0 ? 0.42f : 0.18f));
        g.fillRect (x - 0.5f, ruler.getBottom() - h, 1.0f, h);
    }
    const float x = ruler.getCentreX() + value.current * 0.005f * ruler.getWidth();
    g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.0f), ruler.getCentreX(), 0.0f, colour.withAlpha (0.5f * p), std::abs (x - ruler.getCentreX()) < 1.0f ? x + 1.0f : x, 0.0f, false));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (x, ruler.getCentreX()), ruler.getY(), juce::jmax (x, ruler.getCentreX()), ruler.getBottom()));
    g.setColour (colour.withAlpha (0.3f + 0.7f * p));
    g.fillRoundedRectangle (x - 1.0f, ruler.getY() - 1.0f, 2.0f, ruler.getHeight() + 2.0f, 1.0f);
}

void Miniature::paintGate (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto& t = st::Theme::get();
    const juce::Point<float> c (r.getCentreX(), r.getCentreY() + 5.0f);
    const bool works = raw (proc, ids::gateOpen) > limits::gateOff + 0.05f;
    constexpr float radius = 30.0f, from = -2.2f, span = 4.4f;
    auto angleOf = [&] (float db) { return from + span * juce::jlimit (0.0f, 1.0f, (db + 84.0f) / 84.0f); };
    auto arc = [&] (float a, float b, float thick, juce::Colour col)
    {
        if (b - a < 0.01f) return;
        juce::Path p;
        p.addCentredArc (c.x, c.y, radius, radius, 0.0f, a, b, true);
        g.setColour (col);
        g.strokePath (p, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    const float open = works ? value.current : 1.0f;
    arc (from, from + span, 3.5f, juce::Colours::white.withAlpha (0.07f));
    arc (from, angleOf (level.db), 3.5f, t.spectrum.withAlpha (0.45f * life()).interpolatedWith (colour.withAlpha (0.95f * life()), works ? open : 0.0f));
    if (works)
    {
        const float a = angleOf (raw (proc, ids::gateOpen));
        g.setColour (t.text.withAlpha (life()));
        g.drawLine ({ c.getPointOnCircumference (radius - 4.5f, a), c.getPointOnCircumference (radius + 4.5f, a) }, 1.8f);
    }
    // the lamp
    const float glow = works ? open * life() : 0.0f;
    g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.4f * glow), c.x, c.y, colour.withAlpha (0.0f), c.x + 24.0f, c.y, true));
    g.fillEllipse (juce::Rectangle<float> (48.0f, 48.0f).withCentre (c));
    g.setGradientFill (juce::ColourGradient (t.bg4.interpolatedWith (colour.brighter (0.4f), glow), c.x, c.y - 8.0f, t.bg2.interpolatedWith (colour, glow), c.x, c.y + 8.0f, false));
    g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (c));
}

//==============================================================================
void Miniature::paintCurve (juce::Graphics& g, juce::Rectangle<float> r, float range, const std::function<float (double hz)>& db) const
{
    for (int i = 1; i < 3; ++i)
    {
        const float x = r.getX() + r.getWidth() * (float) i / 3.0f;
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.fillRect (x, r.getY() + 7.0f, 1.0f, r.getHeight() - 14.0f);
    }
    const float mid = r.getCentreY();
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.fillRect (r.getX() + 6.0f, mid - 0.5f, r.getWidth() - 12.0f, 1.0f);
    juce::Path line;
    for (int i = 0; i <= 48; ++i)
    {
        const float f = (float) i / 48.0f;
        const float y = mid - juce::jlimit (-1.0f, 1.0f, db (20.0 * std::pow (1000.0, (double) f)) / range) * (r.getHeight() * 0.5f - 6.0f);
        const float x = r.getX() + r.getWidth() * f;
        if (i == 0) line.startNewSubPath (x, y); else line.lineTo (x, y);
    }
    juce::Path area (line);
    area.lineTo (r.getRight(), mid);
    area.lineTo (r.getX(), mid);
    area.closeSubPath();
    g.setColour (colour.withAlpha (0.24f * life()));
    g.fillPath (area);
    g.setColour (colour.withAlpha (life()));
    g.strokePath (line, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved));
}

void Miniature::paintShape (juce::Graphics& g, juce::Rectangle<float> r) const
{
    auto& shape = proc.getEngine().shape;
    const auto s = proc.readSettings().shape;
    const auto curve = Shape::correction (shape.measured(), shape.hasMeasured(), s);
    paintCurve (g, r, 12.0f, [&] (double hz) { return Shape::curveAt (curve, hz); });
    if (! shape.isAnalysing()) return;
    g.setColour (colour);
    g.fillRect (r.withTop (r.getBottom() - 2.0f).withWidth (r.getWidth() * value.current));
}

void Miniature::paintEq (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto eq = proc.readSettings().eq;
    constexpr float range = 15.0f;
    auto sum = [&] (double hz)
    {
        double db = 0.0;
        for (int b = 0; b < eqband::count; ++b) if (eq.bands[(size_t) b].on) db += VocalEq::magnitudeDb (b, eq.bands[(size_t) b], eq.scale, hz);
        return (float) db;
    };
    paintCurve (g, r, range, sum);
    for (int b = 0; b < eqband::count; ++b)
    {
        const auto& band = eq.bands[(size_t) b];
        if (! band.on || (! eqband::isCut (b) && std::abs (band.gainDb * eq.scale) < 0.05f)) continue;
        const float x = r.getX() + r.getWidth() * (float) (std::log (band.freq / 20.0) / std::log (1000.0));
        const float y = r.getCentreY() - juce::jlimit (-1.0f, 1.0f, sum (band.freq) / range) * (r.getHeight() * 0.5f - 6.0f);
        g.setColour (juce::Colours::white.withAlpha (0.9f * life()));
        g.fillEllipse (juce::Rectangle<float> (4.5f, 4.5f).withCentre ({ x, y }));
    }
}

//==============================================================================
void Miniature::paintEss (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto area = r.reduced (10.0f, 10.0f).withTrimmedTop (12.0f);
    constexpr int segments = 16;
    constexpr float most = 24.0f;
    const float w = area.getWidth() / (float) segments;
    for (int i = 0; i < segments; ++i)
    {
        // lights run from right to left, taller the more is taken away
        const float db = most * (float) (i + 1) / (float) segments;
        const float h = 10.0f + (area.getHeight() - 10.0f) * (float) i / (float) (segments - 1);
        const auto seg = juce::Rectangle<float> (w - 2.0f, h).withPosition (area.getRight() - w * (float) (i + 1) + 1.0f, area.getBottom() - h);
        const float on = juce::jlimit (0.0f, 1.0f, (value.current - db + most / (float) segments) * (float) segments / most) * life();
        g.setColour (juce::Colours::white.withAlpha (0.07f).interpolatedWith (colour.withAlpha (0.95f), on));
        g.fillRoundedRectangle (seg, 1.5f);
    }
    paintReduction (g, r);
}

//==============================================================================
void Miniature::paintComp (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto& t = st::Theme::get();
    const auto type = (CompType) choice (proc, ids::compType);
    if (type == CompType::opto)
    {
        // a needle that falls back from the right
        const juce::Point<float> pivot (r.getCentreX(), r.getBottom() + 26.0f);
        constexpr float radius = 76.0f;
        auto angleOf = [] (float db) { return 0.72f - 1.44f * std::sqrt (juce::jlimit (0.0f, 1.0f, db / 20.0f)); };
        juce::Path arc;
        arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, -0.72f, 0.72f, true);
        g.setColour (t.textDim.withAlpha (0.45f));
        g.strokePath (arc, juce::PathStrokeType (1.2f));
        for (int db : { 0, 1, 3, 6, 10, 20 })
        {
            const float a = angleOf ((float) db);
            g.setColour (t.textDim.withAlpha (0.65f));
            g.drawLine ({ pivot.getPointOnCircumference (radius - 5.0f, a), pivot.getPointOnCircumference (radius, a) }, 1.2f);
        }
        const float a = angleOf (value.current);
        g.setColour (colour.withAlpha (life()));
        g.drawLine ({ pivot.getPointOnCircumference (28.0f, a), pivot.getPointOnCircumference (radius + 2.0f, a) }, 1.8f);
        paintReduction (g, r);
    }
    else if (type == CompType::fet)
    {
        // a row of lights
        static constexpr float steps[] = { 1, 2, 3, 4, 6, 8, 10, 14, 20 };
        constexpr int n = 9;
        const auto area = r.reduced (9.0f, 0.0f);
        const float w = area.getWidth() / (float) n;
        for (int i = 0; i < n; ++i)
        {
            const juce::Point<float> c (area.getRight() - w * ((float) i + 0.5f), area.getCentreY() + 6.0f);
            const float before = i == 0 ? 0.0f : steps[i - 1];
            const float on = juce::jlimit (0.0f, 1.0f, (value.current - before) / (steps[i] - before)) * life();
            g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.45f * on), c.x, c.y, colour.withAlpha (0.0f), c.x + 10.0f, c.y, true));
            g.fillEllipse (juce::Rectangle<float> (20.0f, 20.0f).withCentre (c));
            g.setColour (juce::Colours::white.withAlpha (0.09f).interpolatedWith (colour.interpolatedWith (juce::Colours::white, 0.3f), on));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (c));
        }
        paintReduction (g, r);
    }
    else
    {
        // three bands, lifted or pressed down
        const auto area = r.reduced (16.0f, 10.0f);
        const float w = area.getWidth() / 3.0f;
        for (int i = 0; i < 3; ++i)
        {
            const auto bar = juce::Rectangle<float> (14.0f, area.getHeight()).withCentre ({ area.getX() + w * ((float) i + 0.5f), area.getCentreY() });
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.fillRoundedRectangle (bar, 3.0f);
            const float v = juce::jlimit (-1.0f, 1.0f, bands[(size_t) i].current / 18.0f), mid = bar.getCentreY(), y = mid - v * (bar.getHeight() * 0.5f - 1.0f);
            g.setColour ((v > 0.0f ? t.spectrum : colour).withAlpha (0.9f * life()));
            g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (bar.getX() + 1.0f, juce::jmin (mid, y), bar.getRight() - 1.0f, juce::jmax (mid, y) + 0.5f), 2.0f);
            g.setColour (juce::Colours::white.withAlpha (0.3f));
            g.fillRect (bar.getX() - 4.0f, mid - 0.5f, bar.getWidth() + 8.0f, 1.0f);
        }
    }
}

void Miniature::paintSaturation (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto& t = st::Theme::get();
    const auto s = proc.readSettings().sat;
    const float size = 0.35f + 0.65f * level.norm (-50.0f, -3.0f), half = area.getHeight() * 0.5f - 10.0f;
    juce::Path clean, driven;
    for (int i = 0; i <= 60; ++i)
    {
        const float f = (float) i / 60.0f;
        const float in = size * std::sin (juce::MathConstants<float>::twoPi * (1.5f * f + phase));
        const float out = juce::jlimit (-1.0f, 1.0f, in + s.mix * (Saturation::shape (s.type, s.drive, in) - in));
        const float x = area.getX() + area.getWidth() * f;
        if (i == 0) { clean.startNewSubPath (x, area.getCentreY() - half * in); driven.startNewSubPath (x, area.getCentreY() - half * out); }
        else { clean.lineTo (x, area.getCentreY() - half * in); driven.lineTo (x, area.getCentreY() - half * out); }
    }
    auto faded = [&] (juce::Colour c, float alpha)
    {
        juce::ColourGradient f (c.withAlpha (0.0f), area.getX(), 0.0f, c.withAlpha (0.0f), area.getRight(), 0.0f, false);
        f.addColour (0.2, c.withAlpha (alpha));
        f.addColour (0.8, c.withAlpha (alpha));
        return f;
    };
    g.setGradientFill (faded (t.spectrum, 0.4f * life()));
    g.strokePath (clean, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved));
    g.setGradientFill (faded (colour, (s.mix > 0.001f ? 1.0f : 0.35f) * life()));
    g.strokePath (driven, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

} // namespace stvox
