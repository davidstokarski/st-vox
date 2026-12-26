#include "Miniature.h"

namespace stvox
{

using style::Module;

namespace
{
    juce::Colour lighter (juce::Colour c, float white) { return c.interpolatedWith (juce::Colours::white, white); }
    const juce::Colour resting (0xff5a5862);             // marks and bars at rest

    const juce::PathStrokeType fine (0.7f, juce::PathStrokeType::curved), clear (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    void mark (juce::Graphics& g, float x, float bottom, float height, float width, juce::Colour c)
    {
        g.setColour (c);
        g.fillRoundedRectangle (x - 0.5f * width, bottom - height - 0.5f * width, width, height + width, 0.5f * width);
    }
}

Miniature::Miniature (StVoxProcessor& p, Module m) : proc (p), module (m), colour (style::moduleColour (m))
{
    setInterceptsMouseClicks (false, false);
    if (m == Module::gate) history = std::make_unique<st::HistoryReader> (p.getEngine().gate.history, 1024, 130.0f);
}

std::vector<float> Miniature::state() const
{
    auto round = [] (float v, float steps) { return std::round (v * steps); };
    std::vector<float> s { lit ? 1.0f : 0.0f };
    switch (module)
    {
        case Module::tune:
            s.insert (s.end(), { round (presence.current, 100.0f), round (value.current, 2.0f), (float) note.hashCode() });
            break;
        case Module::gate:
        {
            // an empty picture looks the same wherever it has scrolled to
            const double pos = scroll.getPosition(), oldest = pos - (seconds + 0.2) * history->getFrameRate();
            const bool empty = lastHeard < 0 || (double) lastHeard < oldest;
            s.insert (s.end(), { empty ? -1.0f : (float) std::floor (pos), empty ? 0.0f : (float) (pos - std::floor (pos)), raw (proc, ids::gateOpen) });
            break;
        }
        case Module::shape:
        {
            const auto& shape = proc.getEngine().shape;
            const auto p = proc.readSettings().shape;
            for (float v : shape.measured()) s.push_back (v);
            s.insert (s.end(), { p.amount, p.tiltDb, (float) p.target, shape.hasMeasured() ? 1.0f : 0.0f, shape.isAnalysing() ? 1.0f + round (value.current, 256.0f) : 0.0f });
            break;
        }
        case Module::deEsser: s.push_back (round (value.current, 40.0f)); break;
        case Module::eq:
        {
            const auto eq = proc.readSettings().eq;
            for (const auto& b : eq.bands) s.insert (s.end(), { b.on ? 1.0f : 0.0f, (float) b.freq, (float) b.gainDb, (float) b.q, (float) b.slope });
            s.push_back (eq.scale);
            break;
        }
        case Module::compressor:
            s.insert (s.end(), { (float) choice (proc, ids::compType), round (value.current, 40.0f) });
            for (const auto& b : bands) s.push_back (round (b.current, 20.0f));
            break;
        case Module::saturation:
        {
            const auto p = proc.readSettings().sat;
            s.insert (s.end(), { round (level.norm (-50.0f, -3.0f), 100.0f), phase, p.mix, p.drive, (float) p.type });
            break;
        }
        case Module::count:
        default: break;
    }
    return s;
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
            for (int i = juce::jmin (history->update(), history->size()); --i >= 0;)
                if (const auto& f = history->get (i); juce::jmax (f.inDb, f.outDb) > quiet) lastHeard = (int64_t) history->end() - 1 - i;
            scroll.update (dt, history->end(), history->getFrameRate());
            break;
        case Module::deEsser:    value.setTarget (-e.ess.meterReductionDb.load()); break;
        case Module::compressor:
            value.setTarget (lit ? -e.comp.meterReductionDb.load() : 0.0f);
            for (int i = 0; i < 3; ++i) { bands[(size_t) i].setTarget (lit ? e.comp.bandGainDb (i) : 0.0f); bands[(size_t) i].tick (dt, 16.0f); }
            break;
        case Module::saturation:
            level.update (juce::Decibels::gainToDecibels (e.leadPeak.read(), -100.0f), dt);
            if (level.db > -70.0f) phase = std::fmod (phase + (float) dt * 0.35f, 1.0f);       // the wave rests with the voice
            break;
        case Module::shape: value.setTarget (e.shape.isAnalysing() ? e.shape.progress() : 0.0f); break;
        case Module::eq:
        case Module::count:
        default: break;
    }
    value.tick (dt, value.target > value.current ? 28.0f : 9.0f);
    if ((clock += dt) < 1.0 / 40.0) return;
    clock = 0.0;
    auto now = state();
    if (now == shown) return;
    shown = std::move (now);
    repaint();
}

void Miniature::paint (juce::Graphics& g)
{
    // every module has the same frame: a dark well, with what it does to the level in the corner
    const auto r = getLocalBounds().toFloat();
    well.paint (g, *this, getLocalBounds(), { { life() }, {} }, [&] (juce::Graphics& into) { paintGround (into, r); });
    const juce::Graphics::ScopedSaveState clipped (g);
    if (module == Module::shape || module == Module::eq)            // the others never reach the corners, and such a clip is dear
    {
        juce::Path clip;
        clip.addRoundedRectangle (r, 9.6f);
        g.reduceClipRegion (clip);
    }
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
}

void Miniature::paintGround (juce::Graphics& g, juce::Rectangle<float> r) const
{
    style::paintWell (g, r);
    if (module != Module::tune) return;
    const float bottom = r.getBottom() - 10.3f, half = 0.5f * r.getWidth() - 11.0f;
    for (int i = -10; i <= 10; ++i)
        if (i != 0) mark (g, r.getCentreX() + (float) i * 0.1f * half, bottom, i % 5 == 0 ? 8.2f : 5.5f, 1.2f, resting.withAlpha (life()));
}

namespace
{
    /** A live number in the corner, purple while the module works, its unit in grey. */
    void paintCorner (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& number, const juce::String& unit, float strength, float life)
    {
        const auto& t = st::Theme::get();
        const auto big = st::fonts::semibold (11.6f), small = st::fonts::medium (11.6f);
        const float right = r.getRight() - 8.3f, u = st::fonts::stringWidth (small, unit), n = st::fonts::stringWidth (big, number);
        const auto line = juce::Rectangle<float> (r.getX(), r.getY() + 3.2f, r.getWidth(), 15.0f);
        g.setFont (small);
        g.setColour (t.textFaint.withAlpha (life));
        g.drawText (unit, line.withX (right - u).withWidth (u + 2.0f), juce::Justification::centredLeft, false);
        g.setFont (big);
        g.setColour (t.textFaint.interpolatedWith (lighter (style::liveColour(), 0.2f), strength).withAlpha (life));
        g.drawText (number, line.withX (right - u - 2.8f - n).withWidth (n + 2.0f), juce::Justification::centredLeft, false);
    }
}

void Miniature::paintReduction (juce::Graphics& g, juce::Rectangle<float> r) const
{
    paintCorner (g, r, juce::String (-value.current, 1).replace ("-0.0", "0.0"), "dB", juce::jlimit (0.0f, 1.0f, value.current * 5.0f), life());
}

//==============================================================================
void Miniature::paintTune (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto& t = st::Theme::get();
    const float p = presence.current * life();
    g.setFont (st::fonts::semibold (24.9f));
    g.setColour (t.text.withAlpha (0.22f + 0.78f * p));
    g.drawText (note.isEmpty() ? juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x93")) : note, r.withHeight (30.0f).translated (0.0f, 14.6f), juce::Justification::centred, false);
    const int cents = juce::roundToInt (value.current);
    paintCorner (g, r, (cents > 0 ? "+" : "") + juce::String (cents), "ct", cents == 0 ? 0.0f : presence.current, 0.4f + 0.6f * p);

    // the pull of the correction, on the ruler of cents that paintGround() draws
    const float bottom = r.getBottom() - 10.3f, middle = r.getCentreX(), half = 0.5f * r.getWidth() - 11.0f;
    const float x = middle + value.current * 0.01f * half;
    g.setColour (style::liveColour().withAlpha (0.28f * p));
    g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (x, middle), bottom - 14.4f, juce::jmax (x, middle), bottom), 2.0f);
    mark (g, middle, bottom, 13.7f, 1.6f, t.curve.withAlpha ((0.45f + 0.55f * p) * life()));
    if (std::abs (x - middle) > 0.8f) mark (g, x, bottom + 0.7f, 15.8f, 2.0f, lighter (style::liveColour(), 0.15f).withMultipliedAlpha (p));
}

//==============================================================================
/** The last seconds of the voice as they leave the gate, against the level it opens at. What it holds back is purple. */
void Miniature::paintGate (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto warm = style::leadColour(), purple = style::liveColour();
    const float x0 = r.getX() + 5.5f, x1 = r.getRight() - 5.5f, ground = r.getBottom() - 8.3f, top = r.getY() + 12.4f;
    const double framesPerPixel = seconds * history->getFrameRate() / (double) (x1 - x0), pos = scroll.getPosition();
    auto yOf = [&] (float db) { return ground - 1.4f - (ground - 1.4f - top) * juce::jlimit (0.0f, 1.0f, (db - quiet) / 78.0f); };

    // peaks of a few px each, at multiples of their length on the absolute time axis
    const auto per = juce::jmax ((int64_t) 1, (int64_t) std::llround (framesPerPixel * 2.5));
    const int64_t newest = juce::jmin ((int64_t) history->end() - 1, (int64_t) std::floor (pos)), begin = (int64_t) history->begin();
    struct Point { float x, in, out; };
    std::vector<Point> points;
    for (int64_t b = juce::jmax ((begin + per - 1) / per, ((int64_t) (pos - (double) (x1 - x0) * framesPerPixel)) / per - 1); history->size() > 1 && b <= newest / per; ++b)
    {
        st::LevelHistory::Frame peak;
        for (int64_t f = b * per; f < (b + 1) * per && f <= newest; ++f)
        {
            peak.inDb = juce::jmax (peak.inDb, history->at ((uint32_t) f).inDb);
            peak.outDb = juce::jmax (peak.outDb, history->at ((uint32_t) f).outDb);
        }
        const double middle = juce::jmin (pos, ((double) b + 0.5) * (double) per);
        points.push_back ({ x1 - (float) ((pos - middle) / framesPerPixel), yOf (peak.inDb), yOf (peak.outDb) });
    }
    // silence before the first sound, and up to the edge
    if (points.empty()) points.push_back ({ x1, yOf (quiet), yOf (quiet) });
    if (points.front().x > x0) points.insert (points.begin(), { juce::jmin (x0, points.front().x), points.front().x > x0 + 6.0f ? yOf (quiet) : points.front().in, points.front().x > x0 + 6.0f ? yOf (quiet) : points.front().out });
    if (points.back().x < x1) points.push_back ({ x1, points.back().in, points.back().out });

    const juce::Graphics::ScopedSaveState inside (g);
    g.reduceClipRegion (juce::Rectangle<float> (x0, r.getY(), x1 - x0, r.getHeight()).getSmallestIntegerContainer());
    auto line = [&] (float lean, bool ends)
    {
        juce::Path p;
        for (size_t i = 0; i < points.size(); ++i)
        {
            const float y = points[i].out + (ground - points[i].out) * lean;
            if (i == 0) p.startNewSubPath (points[i].x, y); else p.lineTo (points[i].x, y);
        }
        if (ends) { p.lineTo (points.back().x, ground); p.lineTo (points.front().x, ground); p.closeSubPath(); }
        return p;
    };
    juce::Path held;
    float most = 0.0f;
    for (size_t i = 0; i < points.size(); ++i)
    {
        most = juce::jmax (most, points[i].out - points[i].in);
        if (i == 0) held.startNewSubPath (points[i].x, points[i].in); else held.lineTo (points[i].x, points[i].in);
    }
    if (most > 0.5f)
    {
        juce::Path edge (held);
        for (size_t i = points.size(); i-- > 0;) held.lineTo (points[i].x, points[i].out);
        held.closeSubPath();
        g.setColour (purple.withAlpha (0.26f * life()));
        g.fillPath (held);
    }
    g.setColour (warm.withAlpha (0.1f * life()));
    g.fillPath (line (0.0f, true));
    int k = 0;
    for (float lean : { 0.3f, 0.55f, 0.78f })
    {
        g.setColour (warm.withAlpha ((0.32f - 0.08f * (float) k++) * life()));
        g.strokePath (line (lean, false), fine);
    }
    g.setColour (lighter (warm, 0.15f).withAlpha (life()));
    g.strokePath (line (0.0f, false), clear);

    if (const float open = raw (proc, ids::gateOpen); open > limits::gateOff + 0.05f)
    {
        const float y = yOf (open);
        g.setColour (purple.withAlpha (life()));
        for (float x = x0 + 1.4f; x < x1 - 2.0f; x += 4.8f) g.fillRoundedRectangle (x, y - 0.55f, 2.5f, 1.1f, 0.55f);
    }
}

//==============================================================================
void Miniature::paintCurve (juce::Graphics& g, juce::Rectangle<float> r, float range, int threads, float fill, const std::function<float (double hz)>& db) const
{
    const float mid = r.getCentreY();
    constexpr int steps = 64;
    std::array<float, steps + 1> y;
    for (int i = 0; i <= steps; ++i)
        y[(size_t) i] = juce::jlimit (-1.0f, 1.0f, db (20.0 * std::pow (1000.0, (double) i / steps)) / range) * (r.getHeight() * 0.5f - 5.0f);
    auto line = [&] (float part)
    {
        juce::Path p;
        for (int i = 0; i <= steps; ++i)
        {
            const juce::Point<float> at (r.getX() + r.getWidth() * (float) i / (float) steps, mid - part * y[(size_t) i]);
            if (i == 0) p.startNewSubPath (at); else p.lineTo (at);
        }
        return p;
    };
    auto area = line (1.0f);
    area.lineTo (r.getRight(), mid);
    area.lineTo (r.getX(), mid);
    area.closeSubPath();
    g.setColour (colour.withAlpha (fill * life()));
    g.fillPath (area);
    g.setColour (colour.withAlpha (0.35f * life()));
    for (int i = 1; i <= threads; ++i) g.strokePath (line ((float) i / (float) (threads + 1)), fine);
    g.setColour (lighter (colour, 0.15f).withAlpha (life()));
    g.strokePath (line (1.0f), clear);
}

void Miniature::paintShape (juce::Graphics& g, juce::Rectangle<float> r) const
{
    auto& shape = proc.getEngine().shape;
    const auto s = proc.readSettings().shape;
    const auto curve = Shape::correction (shape.measured(), shape.hasMeasured(), s);
    g.setColour (juce::Colours::white.withAlpha (0.14f));
    g.fillRect (r.getX(), r.getCentreY() - 0.35f, r.getWidth(), 0.7f);
    const bool flat = std::all_of (curve.begin(), curve.end(), [] (float v) { return std::abs (v) < 0.05f; });
    paintCurve (g, r, 12.0f, flat ? 0 : 2, 0.2f, [&] (double hz) { return Shape::curveAt (curve, hz); });
    if (! shape.isAnalysing()) return;
    g.setColour (colour);
    g.fillRect (r.withTop (r.getBottom() - 1.8f).withWidth (r.getWidth() * value.current));
}

void Miniature::paintEq (juce::Graphics& g, juce::Rectangle<float> r) const
{
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    for (float f : { 0.33f, 0.67f }) g.fillRect (r.getX() + r.getWidth() * f - 0.35f, r.getY() + 5.5f, 0.7f, r.getHeight() - 11.0f);
    const auto eq = proc.readSettings().eq;
    constexpr float range = 15.0f;
    auto sum = [&] (double hz)
    {
        double db = 0.0;
        for (int b = 0; b < eqband::count; ++b) if (eq.bands[(size_t) b].on) db += VocalEq::magnitudeDb (b, eq.bands[(size_t) b], eq.scale, hz);
        return (float) db;
    };
    paintCurve (g, r, range, 0, 0.15f, sum);
    for (int b = 0; b < eqband::count; ++b)
    {
        const auto& band = eq.bands[(size_t) b];
        if (! band.on || (! eqband::isCut (b) && std::abs (band.gainDb * eq.scale) < 0.05f)) continue;
        const float x = r.getX() + r.getWidth() * (float) (std::log (band.freq / 20.0) / std::log (1000.0));
        const float y = r.getCentreY() - juce::jlimit (-1.0f, 1.0f, sum (band.freq) / range) * (r.getHeight() * 0.5f - 5.0f);
        const auto ring = juce::Rectangle<float> (5.8f, 5.8f).withCentre ({ x, y });
        g.setColour (juce::Colour (0xff19181c));
        g.fillEllipse (ring);
        g.setColour (lighter (colour, 0.3f).withMultipliedAlpha (0.35f + 0.65f * life()));
        g.drawEllipse (ring, 1.25f);
    }
}

//==============================================================================
void Miniature::paintEss (juce::Graphics& g, juce::Rectangle<float> r) const
{
    // the bars light up from right to left, more of them the more is taken away
    constexpr int count = 15;
    const float bottom = r.getBottom() - 9.6f, tall = r.getHeight() - 30.3f;
    auto from = [] (int i) { return 24.0f * std::pow ((float) i / (float) count, 1.6f); };
    for (int i = 0; i < count; ++i)
    {
        const int place = count - 1 - i;                                    // 0 = the rightmost
        const float x = r.getX() + 12.4f + (float) i * (r.getWidth() - 24.8f) / (float) (count - 1);
        const float on = juce::jlimit (0.0f, 1.0f, (value.current - from (place)) / (from (place + 1) - from (place)));
        const float h = tall * (1.0f - (float) i / 17.0f) * (1.0f - 0.25f * on);
        mark (g, x, bottom, h, 3.4f, resting.withAlpha (0.75f).interpolatedWith (lighter (colour, 0.1f), on).withMultipliedAlpha (life()));
    }
    paintReduction (g, r);
}

//==============================================================================
void Miniature::paintComp (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto purple = style::reductionColour();
    const auto type = (CompType) choice (proc, ids::compType);
    if (type == CompType::opto)
    {
        // a needle that falls back from the right and leaves what is taken away behind it
        const juce::Point<float> pivot (r.getCentreX(), r.getBottom() + 26.0f);
        constexpr float radius = 76.0f;
        auto angleOf = [] (float db) { return 0.72f - 1.44f * std::sqrt (juce::jlimit (0.0f, 1.0f, db / 20.0f)); };
        auto arc = [&] (float at, float a0, float a1)
        {
            juce::Path p;
            p.addCentredArc (pivot.x, pivot.y, at, at, 0.0f, a0, a1, true);
            return p;
        };
        g.setColour (resting.withAlpha (life()));
        g.strokePath (arc (radius, -0.72f, 0.72f), juce::PathStrokeType (1.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        for (int db : { 0, 1, 3, 6, 10, 20 })
        {
            const float a = angleOf ((float) db);
            g.drawLine ({ pivot.getPointOnCircumference (radius - 5.0f, a), pivot.getPointOnCircumference (radius, a) }, 1.1f);
        }
        const float a = angleOf (value.current);
        if (value.current > 0.05f)
        {
            juce::Path swept;
            swept.addCentredArc (pivot.x, pivot.y, radius - 8.0f, radius - 8.0f, 0.0f, a, 0.72f, true);
            swept.addCentredArc (pivot.x, pivot.y, 36.0f, 36.0f, 0.0f, 0.72f, a);
            swept.closeSubPath();
            g.setColour (purple.withAlpha (0.2f * life()));
            g.fillPath (swept);
            g.setColour (purple.withAlpha (0.35f * life()));
            for (float at : { radius - 8.0f, radius - 18.0f, radius - 28.0f }) g.strokePath (arc (at, a, 0.72f), fine);
        }
        juce::Path needle;
        needle.startNewSubPath (pivot.getPointOnCircumference (30.0f, a));
        needle.lineTo (pivot.getPointOnCircumference (radius + 2.0f, a));
        g.setColour (lighter (purple, 0.15f).withMultipliedAlpha (life()));
        g.strokePath (needle, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        paintReduction (g, r);
    }
    else if (type == CompType::fet)
    {
        // a row of marks, lit from the right
        static constexpr float steps[] = { 1, 2, 3, 4, 6, 8, 10, 14, 20 };
        constexpr int n = 9;
        for (int i = 0; i < n; ++i)
        {
            const float x = r.getRight() - 14.0f - (float) i * (r.getWidth() - 28.0f) / (float) (n - 1);
            const float before = i == 0 ? 0.0f : steps[i - 1];
            const float on = juce::jlimit (0.0f, 1.0f, (value.current - before) / (steps[i] - before));
            mark (g, x, r.getBottom() - 22.0f, 20.0f, 3.4f, resting.withAlpha (0.75f).interpolatedWith (lighter (purple, 0.1f), on).withMultipliedAlpha (life()));
        }
        paintReduction (g, r);
    }
    else
    {
        // three bands, lifted or pressed down
        const auto area = r.reduced (16.0f, 11.0f);
        const float w = area.getWidth() / 3.0f, mid = area.getCentreY();
        for (int i = 0; i < 3; ++i)
        {
            const float x = area.getX() + w * ((float) i + 0.5f), half = area.getHeight() * 0.5f;
            mark (g, x, area.getBottom() - 5.0f, area.getHeight() - 10.0f, 10.0f, juce::Colours::white.withAlpha (0.06f));
            const float v = juce::jlimit (-1.0f, 1.0f, bands[(size_t) i].current / 18.0f), y = mid - v * (half - 1.0f);
            const auto c = v > 0.0f ? style::leadColour() : purple;
            const auto moved = juce::Rectangle<float>::leftTopRightBottom (x - 5.0f, juce::jmin (mid, y), x + 5.0f, juce::jmax (mid, y));
            {
                const juce::Graphics::ScopedSaveState inBar (g);
                juce::Path shape;
                shape.addRoundedRectangle (x - 5.0f, area.getY(), 10.0f, area.getHeight(), 5.0f);
                g.reduceClipRegion (shape);
                g.setColour (c.withAlpha (0.3f * life()));
                g.fillRect (moved);
                g.setColour (c.withAlpha (0.3f * life()));
                for (float part : { 0.33f, 0.66f }) g.fillRect (moved.withY (mid + (y - mid) * part - 0.35f).withHeight (0.7f));
            }
            g.setColour (juce::Colours::white.withAlpha (0.2f));
            g.fillRoundedRectangle (x - 10.0f, mid - 0.4f, 20.0f, 0.8f, 0.4f);
            g.setColour (lighter (c, 0.15f).withAlpha (life()));
            g.fillRoundedRectangle (x - 6.5f, y - 0.9f, 13.0f, 1.8f, 0.9f);
        }
    }
}

//==============================================================================
void Miniature::paintSaturation (juce::Graphics& g, juce::Rectangle<float> area) const
{
    const auto s = proc.readSettings().sat;
    const float size = 0.35f + 0.65f * level.norm (-50.0f, -3.0f), half = area.getHeight() * 0.5f - 10.0f, mid = area.getCentreY();
    constexpr int steps = 60;
    std::array<float, steps + 1> clean, driven;
    for (int i = 0; i <= steps; ++i)
    {
        const float in = size * std::sin (juce::MathConstants<float>::twoPi * (1.5f * (float) i / (float) steps + phase));
        clean[(size_t) i] = half * in;
        driven[(size_t) i] = half * juce::jlimit (-1.0f, 1.0f, in + s.mix * (Saturation::shape (s.type, s.drive, in) - in));
    }
    auto line = [&] (float part)
    {
        juce::Path p;
        for (int i = 0; i <= steps; ++i)
        {
            const juce::Point<float> at (area.getX() + area.getWidth() * (float) i / (float) steps, mid - clean[(size_t) i] - part * (driven[(size_t) i] - clean[(size_t) i]));
            if (i == 0) p.startNewSubPath (at); else p.lineTo (at);
        }
        return p;
    };
    auto faded = [&] (juce::Colour c, float alpha)
    {
        juce::ColourGradient f (c.withAlpha (0.0f), area.getX(), 0.0f, c.withAlpha (0.0f), area.getRight(), 0.0f, false);
        f.addColour (0.2, c.withAlpha (alpha));
        f.addColour (0.8, c.withAlpha (alpha));
        return f;
    };
    // the voice, and in purple what becomes of it
    const float worked = s.mix > 0.001f ? 1.0f : 0.35f;
    auto between = line (1.0f);
    for (int i = steps; i >= 0; --i) between.lineTo (area.getX() + area.getWidth() * (float) i / (float) steps, mid - clean[(size_t) i]);
    between.closeSubPath();
    g.setGradientFill (faded (colour, 0.3f * life()));
    g.fillPath (between);
    if (s.mix > 0.001f)
    {
        g.setGradientFill (faded (colour, 0.35f * life()));
        g.strokePath (line (0.5f), fine);
    }
    g.setGradientFill (faded (style::leadColour(), 0.55f * life()));
    g.strokePath (line (0.0f), juce::PathStrokeType (0.9f, juce::PathStrokeType::curved));
    g.setGradientFill (faded (lighter (colour, 0.15f), worked * life()));
    g.strokePath (line (1.0f), juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

} // namespace stvox
