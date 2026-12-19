#include "Displays.h"
#include <numeric>

namespace stvox
{

using style::Module;

namespace
{
    float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

    /** A hue a little lighter: lines and numbers on the dark displays. */
    juce::Colour lighter (juce::Colour c, float white) { return c.interpolatedWith (juce::Colours::white, white); }

    /** Where a component's top left falls between two device pixels, at `scale` device pixels to a px of its own. */
    juce::Point<float> pixelPhase (const juce::Component& c, float scale)
    {
        auto* top = c.getTopLevelComponent();
        const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
        if (top == nullptr || own <= 0.0f) return {};
        const auto p = top->getLocalPoint (&c, juce::Point<float>()) * (scale / own);
        auto part = [] (float v) { const float f = std::round ((v - std::floor (v)) * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
        return { part (p.x), part (p.y) };
    }

    /** An opaque colour laid over an opaque pixel with opacity `a` (0..256); two channels at a time. */
    inline juce::uint32 blended (juce::uint32 p, juce::uint32 colour, juce::uint32 a) noexcept
    {
        constexpr juce::uint32 odd = 0x00ff00ffu, half = 0x00800080u;
        const juce::uint32 keep = 256u - a;
        return ((((colour & odd) * a + (p & odd) * keep + half) >> 8) & odd)
             | (((((colour >> 8) & odd) * a + ((p >> 8) & odd) * keep + half)) & ~odd);
    }

    /** The screen every display is drawn on: graphite, darker towards its lower edge. */
    juce::Colour screenAt (float part)
    {
        static const juce::Colour top (0xff1b1a1f), middle (0xff121115), bottom (0xff0f0e11);
        return part < 0.5f ? top.interpolatedWith (middle, 2.0f * part) : middle.interpolatedWith (bottom, 2.0f * part - 1.0f);
    }

    /** Dark pill with a fine warm edge: the sung note, the handle of a threshold. */
    void drawPill (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float lit, float presence)
    {
        const float round = r.getHeight() * 0.5f;
        g.setColour (c.interpolatedWith (juce::Colour (0xff17161a), 0.66f - 0.1f * lit).withMultipliedAlpha (presence));
        g.fillRoundedRectangle (r, round);
        g.setColour (c.withAlpha ((0.7f + 0.3f * lit) * presence));
        g.drawRoundedRectangle (r.reduced (0.35f), round - 0.35f, 0.75f);
    }

    /** Slim upright handle on a vertical line: dark, outlined in warm white, with a light dash. */
    void drawHandle (juce::Graphics& g, juce::Point<float> centre, bool active)
    {
        const auto& t = st::Theme::get();
        const auto r = juce::Rectangle<float> (8.0f, 17.0f).withCentre (centre);
        st::paint::softShadow (g, r, 4.0f, 4.0f, 0.4f);
        g.setColour (juce::Colour (0xff26242b));
        g.fillRoundedRectangle (r, 4.0f);
        g.setColour (lighter (t.accent, active ? 0.5f : 0.2f));
        g.drawRoundedRectangle (r, 4.0f, 1.05f);
        g.fillRoundedRectangle (juce::Rectangle<float> (1.1f, 6.0f).withCentre (centre), 0.55f);
    }

    /** Text in a soft dark pill. */
    void drawTag (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Colour colour, float height = 11.5f)
    {
        g.setColour (st::Theme::get().bg1.withAlpha (0.92f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (juce::Colours::white.withAlpha (0.1f));
        g.drawRoundedRectangle (r.reduced (0.35f), r.getHeight() * 0.5f - 0.35f, 0.7f);
        g.setColour (colour);
        g.setFont (st::fonts::semibold (height));
        g.drawText (text, r, juce::Justification::centred, false);
    }

    /** The grip that carries a threshold value. */
    void drawGrip (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, bool active)
    {
        st::paint::softShadow (g, r, r.getHeight() * 0.5f, 7.0f, 0.4f);
        drawPill (g, r, st::Theme::get().accent, active ? 1.0f : 0.0f, 1.0f);
        g.setColour (st::Theme::get().text);
        g.setFont (st::fonts::semibold (12.0f));
        g.drawText (text, r, juce::Justification::centred, false);
    }

    void drawHint (juce::Graphics& g, const juce::String& title, const juce::String& text, juce::Rectangle<float> r)
    {
        const auto& t = st::Theme::get();
        const auto c = r.getCentre();
        const auto dark = screenAt (0.48f);
        juce::ColourGradient shade (dark.withAlpha (0.97f), c.x, c.y, dark.withAlpha (0.0f), c.x + 330.0f, c.y, true);
        shade.addColour (0.62, dark.withAlpha (0.92f));
        g.setGradientFill (shade);
        g.saveState();
        g.addTransform (juce::AffineTransform::scale (1.0f, 0.36f, c.x, c.y));
        g.fillEllipse (c.x - 330.0f, c.y - 330.0f, 660.0f, 660.0f);
        g.restoreState();
        g.setColour (t.text);
        g.setFont (st::fonts::semibold (17.0f));
        g.drawText (title, r.withSizeKeepingCentre (r.getWidth(), 24.0f).translated (0.0f, -13.0f), juce::Justification::centred, false);
        g.setColour (t.textDim);
        g.setFont (st::fonts::medium (13.0f));
        g.drawText (text, r.withSizeKeepingCentre (r.getWidth(), 20.0f).translated (0.0f, 12.0f), juce::Justification::centred, false);
    }
}

//==============================================================================
bool ColumnRaster::begin (juce::Graphics& g, const juce::Component& owner)
{
    const float wanted = juce::jlimit (1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    const auto device = (owner.getLocalBounds().toFloat() * wanted + where).getSmallestIntegerContainer();
    const int w = juce::jmax (1, device.getRight()), h = juce::jmax (1, device.getBottom());
    if (image.isNull() || w != width || h != height || std::abs (wanted - scale) > 0.001f || where != phase)
    {
        if (image.isNull() || w != width || h != height) image = juce::Image (juce::Image::ARGB, w, h, false);
        width = w;
        height = h;
        scale = wanted;
        phase = where;
        rowOpacity.assign ((size_t) h, 0.0f);
        dirty = true;
    }
    if (! dirty) return false;
    dirty = false;
    data = std::make_unique<juce::Image::BitmapData> (image, juce::Image::BitmapData::writeOnly);
    return true;
}

void ColumnRaster::draw (juce::Graphics& g)
{
    data.reset();
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation (-phase.x, -phase.y).scaled (1.0f / scale));
    g.setOpacity (1.0f);
    g.drawImageAt (image, 0, 0);
}

void ColumnRaster::backdrop (const std::function<juce::Colour (float)>& plain, float from, const std::function<juce::Colour (float)>& rows)
{
    const int start = rows ? juce::jlimit (0, width, juce::roundToInt (from * scale + phase.x)) : width;
    for (int row = 0; row < height; ++row)
    {
        const float y = ((float) row + 0.5f - phase.y) / scale;
        auto* px = reinterpret_cast<juce::uint32*> (data->getLinePointer (row));      // 0xAARRGGBB, JUCE's layout on macOS and Windows
        std::fill (px, px + start, plain (y).getARGB() | 0xff000000u);
        if (start < width) std::fill (px + start, px + width, rows (y).getARGB() | 0xff000000u);
    }
}

/** A line in pixels, and how gently it may be cut off in each column: a steep stretch is spread over as many rows as it
    crosses. Lines don't reach over gaps. */
void ColumnRaster::place (const Columns& from, Columns& to, Columns& soft, const Columns& across) const
{
    const auto n = (size_t) width;
    to.resize (n);
    soft.resize (n);
    for (size_t i = 0; i < n; ++i) to[i] = toY (from[i]);
    for (size_t i = 0; i < n; ++i)
    {
        const size_t l = i > 0 && across[i - 1] > 0.0f ? i - 1 : i, r = i + 1 < n && across[i + 1] > 0.0f ? i + 1 : i;
        soft[i] = 1.0f / juce::jmax (1.0f, std::abs (to[r] - to[l]) / (float) juce::jmax ((size_t) 1, r - l));
    }
}

void ColumnRaster::body (const Columns& top, const Columns& bottom, juce::Colour colour, float a0, float y0, float a1, float y1, const Columns& across)
{
    place (top, a, softA, across);
    place (bottom, b, softB, across);
    int x0 = width, x1 = 0;
    float first = (float) height, last = 0.0f;
    for (int x = 0; x < width; ++x)
    {
        const auto i = (size_t) x;
        if (across[i] < 0.003f || b[i] <= a[i]) continue;
        x0 = juce::jmin (x0, x);
        x1 = x + 1;
        first = juce::jmin (first, a[i] - 1.0f / softA[i]);
        last = juce::jmax (last, b[i] + 1.0f / softB[i]);
    }
    const juce::uint32 ink = colour.getARGB();
    const int r0 = juce::jmax (0, (int) std::floor (first)), r1 = juce::jmin (height, (int) std::ceil (last) + 1);
    const float* ta = a.data(); const float* tb = b.data(); const float* sa = softA.data(); const float* sb = softB.data(); const float* al = across.data();
    for (int row = r0; row < r1; ++row)
    {
        const float yy = (float) row + 0.5f;
        const float strength = 256.0f * clamp01 (juce::jmap (clamp01 (((yy - phase.y) / scale - y0) / (y1 - y0)), a0, a1));
        if (strength < 0.5f) continue;
        auto* px = reinterpret_cast<juce::uint32*> (data->getLinePointer (row));
        for (int x = x0; x < x1; ++x)
        {
            const float cover = clamp01 ((yy - ta[x]) * sa[x] + 0.5f) * clamp01 ((tb[x] - yy) * sb[x] + 0.5f);
            px[x] = blended (px[x], ink, (juce::uint32) (strength * cover * al[x] + 0.5f));
        }
    }
}

void ColumnRaster::line (const Columns& y, float thickness, juce::Colour colour, float alpha, const Columns& across)
{
    const float half = 0.5f * thickness * scale, full = juce::jmin (1.0f, 2.0f * half), beside = juce::jlimit (0.0f, 1.0f, half - 0.5f);
    const juce::uint32 ink = colour.getARGB() | 0xff000000u;
    const int rowStep = data->lineStride / 4;
    a.resize ((size_t) width);
    for (size_t i = 0; i < a.size(); ++i) a[i] = toY (y[i]);

    // how far the line runs up or down within a column
    struct Span
    {
        float centre = 0.0f, reach = 0.0f, weight = 0.0f;         // weight: 0 = level, 1 = steep
        float cover (float yy) const noexcept { return weight * clamp01 (reach + 0.5f - std::abs (yy - centre)); }
    };
    auto span = [&] (int x) -> Span
    {
        if (x < 0 || x >= width || across[(size_t) x] <= 0.0f) return {};
        const float here = a[(size_t) x];
        const float before = x > 0 && across[(size_t) x - 1] > 0.0f ? 0.5f * (a[(size_t) x - 1] + here) : here;      // halfway to its neighbours
        const float after = x + 1 < width && across[(size_t) x + 1] > 0.0f ? 0.5f * (a[(size_t) x + 1] + here) : here;
        const float lo = juce::jmin (before, here, after), hi = juce::jmax (before, here, after);
        return { 0.5f * (lo + hi), 0.5f * (hi - lo), clamp01 (0.5f * (hi - lo) - 0.5f) };
    };

    Span left, here = span (0);
    for (int x = 0; x < width; ++x)
    {
        const auto right = span (x + 1);
        const float opacity = juce::jmin (1.0f, alpha * across[(size_t) x]);
        if (opacity >= 0.003f)
        {
            const float yc = here.centre, stretch = std::sqrt (1.0f + 4.0f * here.reach * here.reach);
            const float reach = juce::jmin ((half + 0.5f) * stretch, half + 0.5f + here.reach);
            float top = yc - reach, bottom = yc + reach;
            // a steep stretch in the next column is wider than that column: it covers part of this one
            const bool steep = beside > 0.0f && (left.weight > 0.0f || right.weight > 0.0f);
            if (steep)
                for (const auto& n : { left, right })
                    if (n.weight > 0.0f) { top = juce::jmin (top, n.centre - n.reach - 0.5f); bottom = juce::jmax (bottom, n.centre + n.reach + 0.5f); }

            const int y0 = juce::jmax (0, (int) std::floor (top - 0.5f)), y1 = juce::jmin (height - 1, (int) std::ceil (bottom - 0.5f));
            const float perRow = 1.0f / stretch, strength = 256.0f * opacity;
            if (y0 <= y1)
            {
                auto* px = reinterpret_cast<juce::uint32*> (data->getPixelPointer (x, y0));
                for (int row = y0; row <= y1; ++row, px += rowStep)
                {
                    const float yy = (float) row + 0.5f, off = std::abs (yy - yc);
                    float cover = juce::jmin (full, half + 0.5f - off * perRow, reach - off);
                    if (steep) cover = juce::jmax (cover, beside * juce::jmax (left.cover (yy), right.cover (yy)));
                    if (cover > 0.0f) *px = blended (*px, ink, (juce::uint32) (strength * cover + 0.5f));
                }
            }
        }
        left = here;
        here = right;
    }
}

void ColumnRaster::glow (const Columns& y, float thickness, float blur, juce::Colour colour, float alpha, const Columns& across)
{
    // a wide stroke at low resolution, blurred with two boxes, laid over the picture
    const float cell = juce::jmax (1.0f, 0.5f * blur * scale);
    const int w = (int) std::ceil ((float) width / cell) + 1, h = (int) std::ceil ((float) height / cell) + 1;
    constexpr int r = 2;
    cells.assign ((size_t) w * (size_t) h, 0.0f);
    cellScratch.assign ((size_t) w * (size_t) h, 0.0f);
    const float half = 0.5f * thickness * scale / cell;
    int r0 = h, r1 = 0;
    for (int c = 0; c < w; ++c)
    {
        // the stretch of the line in this column of cells
        float lo = 1.0e9f, hi = -1.0e9f, strength = 0.0f;
        int n = 0;
        for (int x = (int) ((float) c * cell); x < juce::jmin (width, (int) ((float) (c + 1) * cell)); ++x, ++n)
        {
            if (across[(size_t) x] <= 0.0f) continue;
            const float v = toY (y[(size_t) x]) / cell;
            lo = juce::jmin (lo, v);
            hi = juce::jmax (hi, v);
            strength += across[(size_t) x];
        }
        if (strength <= 0.0f) continue;
        strength /= (float) n;
        const float steep = juce::jmin (1.0f, 2.5f / juce::jmax (1.0f, hi - lo + 1.0f));      // a steep stretch glows no stronger than a level one
        const int from = juce::jmax (0, (int) std::floor (lo - half)), to = juce::jmin (h - 1, (int) std::ceil (hi + half));
        for (int row = from; row <= to; ++row)
        {
            const float at = (float) row + 0.5f;
            cells[(size_t) row * (size_t) w + (size_t) c] = strength * juce::jmax (steep, 0.4f) * clamp01 (juce::jmin (at - lo, hi - at) + half + 0.5f);
        }
        r0 = juce::jmin (r0, from);
        r1 = juce::jmax (r1, to + 1);
    }
    if (r1 <= r0) return;
    r0 = juce::jmax (0, r0 - 2 * r);
    r1 = juce::jmin (h, r1 + 2 * r);
    constexpr float share = 1.0f / (float) (2 * r + 1);
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int row = r0; row < r1; ++row)
        {
            const float* s = &cells[(size_t) row * (size_t) w];
            float* d = &cellScratch[(size_t) row * (size_t) w];
            for (int x = 0; x < w; ++x)
            {
                float sum = 0.0f;
                for (int k = -r; k <= r; ++k) sum += s[juce::jlimit (0, w - 1, x + k)];
                d[x] = sum * share;
            }
        }
        for (int row = r0; row < r1; ++row)
        {
            float* d = &cells[(size_t) row * (size_t) w];
            std::fill (d, d + w, 0.0f);
            for (int k = juce::jmax (r0, row - r); k <= juce::jmin (r1 - 1, row + r); ++k)
            {
                const float* s = &cellScratch[(size_t) k * (size_t) w];
                for (int x = 0; x < w; ++x) d[x] += s[x] * share;
            }
        }
    }

    const juce::uint32 ink = colour.getARGB() | 0xff000000u;
    const int top = juce::jmax (0, (int) ((float) r0 * cell)), bottom = juce::jmin (height, (int) ((float) r1 * cell));
    a.resize ((size_t) width);
    b.resize ((size_t) width);
    int held = -1;
    auto stretch = [&] (int row, Columns& out)
    {
        const float* s = &cells[(size_t) juce::jlimit (0, h - 1, row) * (size_t) w];
        const float step = 1.0f / cell;
        for (int x = 0; x < width; ++x)
        {
            const float c = juce::jmax (0.0f, ((float) x + 0.5f) * step - 0.5f);
            const int i = juce::jmin (w - 2, (int) c);
            out[(size_t) x] = s[i] + (s[i + 1] - s[i]) * (c - (float) i);
        }
    };
    for (int row = top; row < bottom; ++row)
    {
        const float at = juce::jmax (0.0f, ((float) row + 0.5f) / cell - 0.5f), mix = at - std::floor (at);
        if ((int) at != held)
        {
            if ((int) at == held + 1 && held >= 0) std::swap (a, b); else stretch ((int) at, a);
            stretch ((int) at + 1, b);
            held = (int) at;
        }
        auto* px = reinterpret_cast<juce::uint32*> (data->getLinePointer (row));
        const float *g0 = a.data(), *g1 = b.data();
        const float strength = 256.0f * clamp01 (alpha);
        for (int x = 0; x < width; ++x)
            px[x] = blended (px[x], ink, (juce::uint32) (strength * (g0[x] + (g1[x] - g0[x]) * mix) + 0.5f));
    }
}

void ColumnRaster::bar (juce::Rectangle<float> r, float radius, juce::Colour colour, float fill, float edge, const Columns& across)
{
    const juce::uint32 ink = colour.getARGB() | 0xff000000u;
    const float cx = r.getCentreX() * scale + phase.x, cy = toY (r.getCentreY()), hw = 0.5f * r.getWidth() * scale, hh = 0.5f * r.getHeight() * scale;
    const float round = juce::jmin (radius * scale, hw, hh), rim = 0.35f * scale;
    const int x0 = juce::jmax (0, (int) std::floor (cx - hw)), x1 = juce::jmin (width, (int) std::ceil (cx + hw) + 1);
    for (int row = juce::jmax (0, (int) std::floor (cy - hh)); row < juce::jmin (height, (int) std::ceil (cy + hh) + 1); ++row)
    {
        auto* px = reinterpret_cast<juce::uint32*> (data->getLinePointer (row));
        const float dy = std::abs ((float) row + 0.5f - cy) - hh + round;
        for (int x = x0; x < x1; ++x)
        {
            const float dx = std::abs ((float) x + 0.5f - cx) - hw + round;
            const float out = std::sqrt (juce::square (juce::jmax (0.0f, dx)) + juce::square (juce::jmax (0.0f, dy))) + juce::jmin (0.0f, juce::jmax (dx, dy)) - round;
            const float inside = clamp01 (0.5f - out), onEdge = inside * clamp01 (rim + 0.5f - std::abs (out + rim));
            px[x] = blended (px[x], ink, (juce::uint32) (256.0f * across[(size_t) x] * (fill * inside + (edge - fill * edge) * onEdge) + 0.5f));
        }
    }
}

void ColumnRaster::upright (float x, float y0, float y1, float alpha)
{
    const float at = x * scale + phase.x, half = juce::jmax (0.5f, 0.35f * scale);
    for (int column = juce::jmax (0, (int) std::floor (at - half)); column < juce::jmin (width, (int) std::ceil (at + half) + 1); ++column)
    {
        const float cover = clamp01 (half + 0.5f - std::abs ((float) column + 0.5f - at));
        if (cover <= 0.0f) continue;
        for (int row = juce::jmax (0, (int) toY (y0)); row < juce::jmin (height, (int) toY (y1)); ++row)
        {
            const float part = (((float) row + 0.5f - phase.y) / scale - y0) / (y1 - y0);
            auto& px = *reinterpret_cast<juce::uint32*> (data->getPixelPointer (column, row));
            px = blended (px, 0xffffffffu, (juce::uint32) (256.0f * alpha * cover * clamp01 (3.3f * juce::jmin (part, 1.0f - part)) + 0.5f));
        }
    }
}

bool Display::changed (std::initializer_list<float> state)
{
    if (std::equal (state.begin(), state.end(), lastState.begin(), lastState.end())) return false;
    lastState = state;
    return true;
}

//==============================================================================
PitchDisplay::PitchDisplay (StVoxProcessor& p) : Display (p), reader (p.getEngine().tune.history, 2048)
{
    centre.snap (59.0f);
}

void PitchDisplay::shown (bool visible) { proc.getEngine().watchPitch.store (visible); }

void PitchDisplay::tick (double dt)
{
    reader.update();
    scroll.update (dt, reader.end(), reader.getFrameRate());

    auto& tune = proc.getEngine().tune;
    const float out = tune.meterOut.load();
    if (out > 1.0f)
    {
        // the notes follow the singer only when a phrase leaves the middle of the display
        const float off = out - centre.target;
        if (std::abs (off) > 4.5f) centre.setTarget (centre.target + (off > 0.0f ? off - 4.5f : off + 4.5f));
        if (const int target = tune.meterTarget.load(); target > 0) note = noteName (target);
        tagY += (1.0f - std::exp (-(float) dt * (tagY > 0.0f ? 18.0f : 1000.0f))) * (yOf (out) - tagY);
    }
    presence.setTarget (out > 1.0f ? 1.0f : 0.0f);
    centre.tick (dt, 2.2f);
    presence.tick (dt, out > 1.0f ? 30.0f : 6.0f);
    const double pos = scroll.getPosition();
    if (changed ({ (float) std::floor (pos), (float) (pos - std::floor (pos)), centre.current, presence.current, tagY, (float) tune.meterTarget.load(), (float) proc.getScaleMask(),
                   raw (proc, ids::root), raw (proc, ids::scale), raw (proc, ids::tuneOn), raw (proc, ids::correctionOn) })) refresh();
}

int PitchDisplay::noteAt (juce::Point<float> p) const
{
    if (p.x > keyWidth || p.y > floor) return -1;
    return juce::roundToInt (centre.current - (p.y - 10.0f - (floor - 10.0f) * 0.5f) / rowHeight());
}

void PitchDisplay::mouseMove (const juce::MouseEvent& e)
{
    const int n = noteAt (e.position);
    if (n == hoverNote) return;
    hoverNote = n;
    setMouseCursor (n >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    setTooltip (n >= 0 ? noteName (n, false) + (stvox::contains (proc.getScaleMask(), n) ? " is in the scale. Click to take it out." : " is not in the scale. Click to add it.") : juce::String());
    refresh();
}

void PitchDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (const int n = noteAt (e.position); n >= 0) toggleScaleNote (proc, n);
}

void PitchDisplay::render (bool on)
{
    const auto warm = style::leadColour(), purple = style::liveColour();
    const float w = (float) getWidth(), h = rowHeight(), tall = (float) getHeight();
    const auto mask = proc.getScaleMask();
    const int root = choice (proc, ids::root);
    const bool hasRoot = proc.getScale() != Scale::chromatic && proc.getScale() != Scale::custom;

    // the rows of the scale, the root's a little lighter
    const float px = raster.pixel();
    raster.backdrop ([tall] (float y) { return screenAt (y / tall); }, keyWidth, [&] (float y)
    {
        const auto base = screenAt (y / tall);
        const int n = juce::roundToInt (centre.current - (y - 10.0f - (floor - 10.0f) * 0.5f) / h);
        if (! stvox::contains (mask, n)) return base;
        const bool isRoot = hasRoot && ((n - root) % 12 + 12) % 12 == 0;
        const float off = std::abs (y - yOf ((float) n));
        const float strip = clamp01 ((h * 0.48f - off) / px + 0.5f) * (isRoot ? 0.04f : 0.016f);
        const float hair = clamp01 ((0.35f - off) / px + 0.5f) * (isRoot ? 0.13f : 0.05f);
        return base.overlaidWith (juce::Colours::white.withAlpha (strip + hair - strip * hair));
    });

    // the traces: one y per column, with a gap wherever there is no voice
    const double pos = scroll.getPosition();
    const float right = w - tagWidth, left = keyWidth;
    const double framesPerPixel = 6.0 * reader.getFrameRate() / (double) (right - left - 8.0f);
    auto xOf = [&] (double frame) { return right - (float) ((pos - frame) / framesPerPixel); };
    const auto columns = (size_t) raster.size();
    for (auto* v : { &sung, &tuned, &high, &low, &across }) v->assign (columns, 0.0f);
    bars.clear();

    auto run = [&] (uint32_t first)
    {
        // one stretch of voice without a break, its jitter from frame to frame taken off
        const size_t n = runSung.size();
        if (n == 0) return;
        for (auto* v : { &runSung, &runTuned })
            for (int pass = 0; pass < 2; ++pass)
            {
                smooth = *v;
                for (size_t i = 1; i + 1 < n; ++i) (*v)[i] = 0.25f * (smooth[i - 1] + smooth[i + 1]) + 0.5f * smooth[i];
            }
        const float x0 = xOf ((double) first), x1 = juce::jmin (right, xOf ((double) first + (double) n - 1.0));
        for (size_t i = (size_t) juce::jmax (0, (int) (x0 / px) - 1); i < columns; ++i)
        {
            const float x = raster.xAt ((int) i);
            if (x < x0) continue;
            if (x > x1) break;
            const float at = juce::jlimit (0.0f, (float) (n - 1), (float) (pos - (double) (right - x) * framesPerPixel - (double) first));
            const size_t k = juce::jmin ((size_t) at, n > 1 ? n - 2 : 0), k1 = juce::jmin (k + 1, n - 1);
            const float f = at - (float) k;
            sung[i] = yOf (runSung[k] + f * (runSung[k1] - runSung[k]));
            tuned[i] = yOf (runTuned[k] + f * (runTuned[k1] - runTuned[k]));
            across[i] = clamp01 ((x - left) / 62.0f) * clamp01 (0.25f + 0.3f * juce::jmin (x - x0, x1 - x));      // out of the dark beside the keyboard; soft ends
        }
    };

    const uint32_t end = reader.end();
    const double oldest = pos - (double) (right - left) * framesPerPixel - 2.0;
    uint32_t f = reader.begin(), runStart = f;
    if ((double) f < oldest) f = (uint32_t) oldest;
    runSung.clear();
    runTuned.clear();
    int laneNote = 0;
    double laneStart = 0.0;
    auto lane = [&] (double until) { if (laneNote > 0) bars.push_back ({ xOf (laneStart), xOf (until), laneNote }); };
    for (float before = 0.0f; f < end && (double) f <= pos + 1.0; ++f)
    {
        const auto& frame = reader.at (f);
        const int target = juce::roundToInt (frame.detDb);
        const bool voiced = frame.inDb > 1.0f;
        if (target != laneNote || ! voiced)
        {
            lane ((double) f);
            laneNote = voiced ? target : 0;
            laneStart = (double) f;
        }
        if (! voiced || (before > 0.0f && std::abs (frame.inDb - before) > 5.0f))
        {
            run (runStart);
            runSung.clear();
            runTuned.clear();
        }
        before = voiced ? frame.inDb : 0.0f;
        if (! voiced) continue;
        if (runSung.empty()) runStart = f;
        runSung.push_back (frame.inDb);
        runTuned.push_back (frame.outDb);
    }
    run (runStart);
    lane (pos);

    // the notes as soft bars; one that has only just been touched is barely there
    high.assign (columns, 0.0f);
    for (size_t i = 0; i < columns; ++i) high[i] = clamp01 ((raster.xAt ((int) i) - left) / 62.0f);
    for (const auto& b : bars)
    {
        const float wide = b.x1 - b.x0, there = smoothstep ((wide - 5.0f) / 18.0f) * (on ? 1.0f : 0.5f);
        if (there > 0.01f)
            raster.bar (juce::Rectangle<float> (b.x0, yOf ((float) b.note) - 4.1f, wide, 12.4f), 6.2f, warm, 0.14f * there, 0.3f * there, high);
    }

    if (! on)
    {
        // nothing is moved: the voice as it is sung
        raster.line (sung, 1.4f, warm, 0.8f, across);
        return;
    }
    for (size_t i = 0; i < columns; ++i) { high[i] = juce::jmin (sung[i], tuned[i]); low[i] = juce::jmax (sung[i], tuned[i]); }
    raster.body (high, low, purple, 0.3f, 0.0f, 0.3f, 1.0f, across);
    raster.line (sung, 0.9f, purple, 0.8f, across);
    raster.glow (tuned, 5.5f, 4.1f, warm, 0.3f, across);
    raster.line (tuned, 1.8f, lighter (warm, 0.2f), 1.0f, across);
}

void PitchDisplay::paintKeys (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const float h = rowHeight();
    const auto mask = proc.getScaleMask();
    const int sounding = presence.current > 0.02f ? proc.getEngine().tune.meterTarget.load() : -1;
    const int first = (int) std::floor (centre.current - rows * 0.5f) - 2, last = first + (int) rows + 5;
    const bool all = proc.getScale() == Scale::chromatic;
    for (int n = first; n <= last; ++n)
    {
        const float y = yOf ((float) n);
        if (y < -h || y > (float) getHeight() + h) continue;
        static constexpr bool black[] = { false, true, false, true, false, false, true, false, true, false, true, false };
        const int pc = ((n % 12) + 12) % 12;
        const bool in = stvox::contains (mask, n), over = n == hoverNote, dark = black[pc];
        const float lit = n == sounding ? juce::jmin (1.0f, presence.current) : 0.0f;
        const auto r = dark ? juce::Rectangle<float> (-6.0f, y - 6.9f, 43.1f, 13.8f) : juce::Rectangle<float> (-6.0f, y - h * 0.5f + 0.8f, 62.4f, h - 1.6f);
        const float round = dark ? 4.1f : 4.8f;
        if (dark && ! in) g.setColour (juce::Colour (0xff1a191d).brighter (over ? 0.12f : 0.0f));
        else
        {
            const float there = (in ? 1.0f : 0.3f) * (dark ? 0.75f : 1.0f);
            auto key = juce::Colour (0xff4a4851);
            if (over) key = key.brighter (0.2f);
            g.setGradientFill (juce::ColourGradient (juce::Colour (0xff34323a).withAlpha (0.5f * there), 0.0f, 0.0f, key.withAlpha (there), r.getRight(), 0.0f, false));
        }
        g.fillRoundedRectangle (r, round);
        g.setColour (juce::Colours::white.withAlpha ((dark && ! in ? 0.05f : 0.08f) * (over ? 1.8f : 1.0f)));
        g.drawRoundedRectangle (r.reduced (0.35f), round - 0.35f, 0.7f);
        if (lit > 0.0f)
        {
            g.setColour (style::leadColour().withAlpha (lit));
            g.fillRoundedRectangle (r, round);
        }
        if (pc != 0 && ! over && ! (in && ! all) && lit < 0.5f) continue;
        const auto name = in || over ? juce::Colour (0xffdddce2) : t.textFaint;
        g.setFont (st::fonts::bold (11.2f));
        g.setColour (name.interpolatedWith (t.bg1, lit));
        // the letters stand in one column
        const float middle = dark ? r.getRight() - 12.0f : 46.8f;
        g.drawText (noteName (n, pc == 0), juce::Rectangle<float> (40.0f, h).withCentre ({ middle, y }), juce::Justification::centred, false);
    }
}

void PitchDisplay::paint (juce::Graphics& g)
{
    const bool on = isOn (proc, ids::tuneOn) && isOn (proc, ids::correctionOn);
    if (raster.begin (g, *this)) render (on);
    raster.draw (g);
    paintKeys (g);

    // the note being sung, at the head of its trace
    if (presence.current > 0.02f && tagY > 0.0f)
    {
        const auto& t = st::Theme::get();
        const auto tag = juce::Rectangle<float> (39.9f, 20.6f).withCentre ({ (float) getWidth() - tagWidth + 29.6f, juce::jlimit (16.0f, floor - 4.0f, tagY) });
        drawPill (g, tag, on ? style::leadColour() : t.textDim, 0.0f, presence.current);
        g.setFont (st::fonts::semibold (12.5f));
        g.setColour (t.text.withAlpha (presence.current));
        g.drawText (note, tag, juce::Justification::centred, false);
    }
}

//==============================================================================
namespace
{
    const st::LevelHistory& historyOf (StVoxProcessor& p, Module m)
    {
        auto& e = p.getEngine();
        return m == Module::gate ? e.gate.history : m == Module::deEsser ? e.ess.history : e.comp.history;
    }
}

DynamicsDisplay::DynamicsDisplay (StVoxProcessor& p, Module m)
    : Display (p), module (m), history (historyOf (p, m)), reader (history, 2048, m == Module::deEsser ? 160.0f : 130.0f)
{
}

std::vector<DynamicsDisplay::Line> DynamicsDisplay::lines() const
{
    const auto s = proc.readSettings();
    if (module == Module::gate)
        return { { s.gate.openDb, "Opening  " + (s.gate.openDb <= limits::gateOff + 0.05f ? juce::String ("Off") : juce::String (s.gate.openDb, 1) + " dB"), true },
                 { juce::jmin (s.gate.closeDb, s.gate.openDb), "Closing  " + (s.gate.closeDb <= limits::gateOff + 0.05f ? juce::String ("Off") : juce::String (s.gate.closeDb, 1) + " dB"), false } };
    if (module == Module::compressor && s.comp.type != CompType::multi)
    {
        const float db = Compressor::thresholdDb (s.comp.type, s.comp.amount);
        return { { db, "Compression  " + juce::String (juce::roundToInt (s.comp.amount * 100.0f)) + "%", true } };
    }
    return {};
}

juce::Rectangle<float> DynamicsDisplay::pill (int index) const
{
    const auto all = lines();
    const auto& l = all[(size_t) index];
    const float w = 142.0f;
    return juce::Rectangle<float> (w, 24.0f).withCentre ({ 18.0f + w * 0.5f + (index == 1 ? w + 10.0f : 0.0f), juce::jlimit (16.0f, (float) getHeight() - 16.0f, yOf (l.db)) });
}

float DynamicsDisplay::ribbonX (float hz) const
{
    const auto r = ribbon();
    return r.getX() + r.getWidth() * std::log (hz / 1000.0f) / std::log (20.0f);
}

int DynamicsDisplay::hitTestItem (juce::Point<float> p) const
{
    const auto all = lines();
    for (int i = 0; i < (int) all.size(); ++i) if (pill (i).expanded (4.0f).contains (p)) return i;
    for (int i = 0; i < (int) all.size(); ++i) if (std::abs (p.y - yOf (all[(size_t) i].db)) < 5.0f && p.y < floor) return i;
    if (module == Module::deEsser && ribbon().expanded (6.0f, 8.0f).contains (p))
    {
        const float lo = ribbonX (raw (proc, ids::essLow)), hi = ribbonX (raw (proc, ids::essHigh));
        if (std::abs (p.x - lo) < 9.0f && std::abs (p.x - lo) <= std::abs (p.x - hi)) return 10;
        if (std::abs (p.x - hi) < 9.0f) return 11;
        if (p.x > lo && p.x < hi) return 12;
    }
    return -1;
}

juce::RangedAudioParameter* DynamicsDisplay::paramFor (int item) const
{
    if (item < 0) return nullptr;
    if (module == Module::gate) return &proc.param (item == 0 ? ids::gateOpen : ids::gateClose);
    if (module == Module::deEsser) return &proc.param (item == 11 ? ids::essHigh : ids::essLow);
    return &proc.param (compAmountId ((CompType) choice (proc, ids::compType)));
}

void DynamicsDisplay::setLine (int item, float db)
{
    if (module == Module::compressor)
    {
        const auto type = (CompType) choice (proc, ids::compType);
        dragParam->setValueNotifyingHost (dragParam->convertTo0to1 (Compressor::amountForThreshold (type, db) * 100.0f));
        return;
    }
    dragParam->setValueNotifyingHost (dragParam->convertTo0to1 (db <= lowest() + 0.5f ? limits::gateOff : db));
    juce::ignoreUnused (item);
}

void DynamicsDisplay::mouseMove (const juce::MouseEvent& e)
{
    const int h = hitTestItem (e.position);
    if (h != hover)
    {
        hover = h;
        setMouseCursor (h < 0 ? juce::MouseCursor::NormalCursor : h >= 10 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
        setTooltip (h == 12 ? "Drag to move the band the de-esser listens to" : h >= 10 ? "Drag: edge of the band the de-esser listens to"
                    : h == 1 ? "Close: below this level the gate shuts (after Hold)" : h == 0 && module == Module::gate ? "Open: the gate opens above this level"
                    : h == 0 ? "Threshold: drag down for more compression" : juce::String());
        refresh();
    }
}

void DynamicsDisplay::mouseDown (const juce::MouseEvent& e)
{
    dragged = hitTestItem (e.position);
    if ((dragged == 10 || dragged == 11) && isOn (proc, ids::essLink)) dragged = 12;      // linked edges move together
    dragParam = paramFor (dragged);
    if (dragParam == nullptr) return;
    proc.undoManager.beginNewTransaction (dragged == 12 ? juce::String ("De-Esser Band") : dragParam->getName (48));
    dragParam->beginChangeGesture();
    if (dragged == 12) proc.param (ids::essHigh).beginChangeGesture();
    grabOffset = dragged < 10 ? yOf (lines()[(size_t) dragged].db) - e.position.y : e.position.x;
}

void DynamicsDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragParam == nullptr) return;
    if (dragged < 10) { setLine (dragged, dbAt (e.position.y + grabOffset)); refresh(); return; }

    const float ratio = std::pow (20.0f, (e.position.x - grabOffset) / ribbon().getWidth());
    grabOffset = e.position.x;
    auto move = [&] (const juce::String& id)
    {
        auto& p = proc.param (id);
        p.setValueNotifyingHost (p.convertTo0to1 (p.convertFrom0to1 (p.getValue()) * ratio));
    };
    const float lo = raw (proc, ids::essLow), hi = raw (proc, ids::essHigh);
    if (dragged == 10) { if (lo * ratio < hi * 0.8f) move (ids::essLow); }
    else if (dragged == 11) { if (hi * ratio > lo * 1.25f) move (ids::essHigh); }
    else if (lo * ratio >= 1000.0f && hi * ratio <= 20000.0f) { move (ids::essLow); move (ids::essHigh); }
    refresh();
}

void DynamicsDisplay::mouseUp (const juce::MouseEvent&)
{
    if (dragParam == nullptr) return;
    if (dragged == 12) proc.param (ids::essHigh).endChangeGesture();
    dragParam->endChangeGesture();
    dragParam = nullptr;
    dragged = -1;
    refresh();
}

void DynamicsDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int item = hitTestItem (e.position);
    if (item == 12) { setParams (proc, "De-Esser Band", { { ids::essLow, 5000.0f }, { ids::essHigh, 11000.0f } }); return; }
    if (auto* p = paramFor (item)) setParams (proc, p->getName (48), { { p->paramID, p->convertFrom0to1 (p->getDefaultValue()) } });
}

void DynamicsDisplay::tick (double dt)
{
    const int fresh = reader.update();
    scroll.update (dt, reader.end(), reader.getFrameRate());
    const float now = fresh > 0 ? reader.peakOfNewest (fresh).grDb : 0.0f;
    reduction = now < reduction ? now : reduction + (now - reduction) * (1.0f - std::exp (-8.0f * (float) dt));
    if (reduction > -0.02f) reduction = 0.0f;
    const auto s = proc.readSettings();
    const bool on = module == Module::gate ? s.gate.on : module == Module::deEsser ? s.ess.on : s.comp.on;
    const double pos = scroll.getPosition();
    if (changed ({ (float) std::floor (pos), (float) (pos - std::floor (pos)), on ? 1.0f : 0.0f, reduction, s.gate.openDb, s.gate.closeDb, (float) s.comp.type, s.comp.amount,
                   s.ess.lowHz, s.ess.highHz, (float) s.ess.intensity })) refresh();
}

/** Reads the history into one y per column: soft curves through the peaks of a few px each. The points sit at multiples of
    their length on the absolute time axis, so the shape never shimmers as it scrolls. Returns false without a history. */
bool DynamicsDisplay::sample()
{
    const int columns = raster.size();
    const float w = (float) getWidth(), bottom = (float) getHeight() + 6.0f, span = (floor - 40.0f) * 0.7f, most = module == Module::gate ? 60.0f : 24.0f;
    const double position = scroll.getPosition(), framesPerPixel = 5.0 * reader.getFrameRate() / (double) juce::jmax (1.0f, w);
    const float right = w + 2.0f;
    for (auto* v : { &in, &out, &gain, &across, &gainAcross, &plain, &worked, &line }) v->resize ((size_t) columns);
    edge.assign ((size_t) columns, bottom);

    const auto per = juce::jmax ((int64_t) 1, (int64_t) std::llround (framesPerPixel * 3.0));
    const int64_t newest = juce::jmin ((int64_t) reader.end() - 1, (int64_t) std::floor (position)), oldest = (int64_t) std::floor (position - (double) w * framesPerPixel);
    const int64_t b1 = newest / per, b0 = juce::jmax (((int64_t) reader.begin() + per - 1) / per, juce::jmax ((int64_t) 0, oldest) / per - 2);
    auto level = [&] (float db) { return db <= lowest() + 0.5f ? bottom : yOf (db); };
    points.clear();
    if (reader.size() >= 2 && newest >= (int64_t) reader.begin())
        for (int64_t b = b0; b <= b1; ++b)
        {
            st::LevelHistory::Frame peak;
            for (int64_t f = b * per; f < (b + 1) * per && f <= newest; ++f)
            {
                const auto& x = reader.at ((uint32_t) f);
                peak.inDb = juce::jmax (peak.inDb, x.inDb);
                peak.outDb = juce::jmax (peak.outDb, x.outDb);
                peak.grDb = st::LevelHistory::strongerGain (peak.grDb, x.grDb);
            }
            points.push_back ({ level (peak.inDb), level (peak.outDb), span * clamp01 (std::abs (juce::jmin (0.0f, peak.grDb)) / most) });
        }
    const size_t n = points.size();
    if (n < 2) return false;

    slopes.assign (n, {});
    for (size_t i = 1; i + 1 < n; ++i)
        for (auto m : { &Point::in, &Point::out, &Point::gain })
        {
            const float d0 = points[i].*m - points[i - 1].*m, d1 = points[i + 1].*m - points[i].*m;
            slopes[i].*m = d0 * d1 > 0.0f ? 2.0f * d0 * d1 / (d0 + d1) : 0.0f;          // never overshoots
        }
    const float legible = w - 54.0f;                    // the scale stands right of this
    for (int x = 0; x < columns; ++x)
    {
        const auto i = (size_t) x;
        const float px = raster.xAt (x);
        const float u = (float) ((position - (double) (right - px) * framesPerPixel) / (double) per - 0.5 - (double) b0);
        const float c = juce::jlimit (0.0f, (float) (n - 1), u);
        const size_t k = juce::jmin ((size_t) c, n - 2);
        const float s = c - (float) k, s2 = s * s, s3 = s2 * s;
        const float h0 = 2.0f * s3 - 3.0f * s2 + 1.0f, h1 = s3 - 2.0f * s2 + s, h2 = 1.0f - h0, h3 = s3 - s2;
        auto at = [&] (float Point::* m) { return h0 * points[k].*m + h1 * slopes[k].*m + h2 * points[k + 1].*m + h3 * slopes[k + 1].*m; };
        in[i] = at (&Point::in);
        out[i] = at (&Point::out);
        gain[i] = at (&Point::gain);
        // history emerges from the dark on the left, and stays back where the scale is read
        across[i] = clamp01 (px / 120.0f) * clamp01 ((u + 1.0f) * 0.2f) * (1.0f - 0.72f * clamp01 ((px - legible + 30.0f) / 60.0f));
        const float there = clamp01 (gain[i] / 3.0f);
        gainAcross[i] = across[i] * there * there * (3.0f - 2.0f * there);              // nothing taken away: no line along the top
    }
    return true;
}

void DynamicsDisplay::render (const EngineSettings& s, bool on)
{
    const auto warm = style::leadColour(), purple = style::reductionColour(), grey = st::Theme::get().spectrum;
    const float tall = (float) getHeight(), life = on ? 1.0f : 0.4f;
    raster.backdrop ([tall] (float y) { return screenAt (y / tall); });
    const bool any = sample();
    const auto columns = (size_t) raster.size();

    // level scale
    const float w = (float) getWidth();
    worked.resize (columns);
    line.resize (columns);
    for (size_t i = 0; i < columns; ++i) worked[i] = clamp01 (4.0f * juce::jmin (raster.xAt ((int) i), w - raster.xAt ((int) i)) / w);
    for (float db = 0.0f; db > lowest(); db -= 12.0f)
    {
        std::fill (line.begin(), line.end(), yOf (db));
        raster.line (line, 0.7f, juce::Colours::white, db > -0.5f ? 0.08f : 0.05f, worked);
    }

    if (any)
    {
        const bool ess = module == Module::deEsser;
        // a level as a soft body, one clear line and a few threads that lean towards the floor
        auto level = [&] (const ColumnRaster::Columns& y, juce::Colour c, float strength, const ColumnRaster::Columns& where)
        {
            raster.body (y, edge, c, 0.17f * strength, 30.0f, 0.035f * strength, floor, where);
            static constexpr float lean[] = { 0.1f, 0.24f, 0.42f, 0.64f }, alpha[] = { 0.2f, 0.15f, 0.11f, 0.07f };
            for (int k = 0; k < 4; ++k)
            {
                for (size_t i = 0; i < columns; ++i) line[i] = y[i] + (tall - y[i]) * lean[k];
                raster.line (line, 0.7f, c, alpha[k] * strength, where);
            }
            raster.line (y, 1.3f, lighter (c, 0.15f), 0.92f * strength, where);
        };
        if (ess)
        {
            // the whole voice in grey; the esses in front of it turn purple where they are turned down
            raster.body (in, edge, grey, 0.2f * life, 30.0f, 0.04f * life, floor, across);
            raster.line (in, 0.8f, grey, 0.34f * life, across);
            const float most = juce::jmax (1.0f, 0.4f * DeEsser::maxReductionDb (s.ess.intensity)), depth = (floor - 40.0f) * 0.7f / 24.0f;
            for (size_t i = 0; i < columns; ++i)
            {
                const float much = clamp01 (gain[i] / (depth * most));
                worked[i] = across[i] * much;
                plain[i] = across[i] - worked[i];
            }
            level (out, warm, 0.8f * life, plain);
            level (out, purple, 1.35f * life, worked);
        }
        else
        {
            if (module == Module::gate)
            {
                // what doesn't get through
                raster.body (in, out, grey, 0.10f * life, 30.0f, 0.05f * life, floor, across);
                raster.line (in, 0.8f, grey, 0.3f * life, across);
            }
            level (out, warm, life, across);
        }

        // what is taken away, hanging from the top
        std::fill (line.begin(), line.end(), -2.0f);
        raster.body (line, gain, purple, 0.34f * life, 0.0f, 0.1f * life, (floor - 40.0f) * 0.7f, gainAcross);
        raster.glow (gain, 4.0f, 4.0f, purple, 0.28f * life, gainAcross);
        for (float part : { 0.75f, 0.5f, 0.25f })
        {
            for (size_t i = 0; i < columns; ++i) line[i] = gain[i] * part;
            raster.line (line, 0.7f, purple, (0.14f + 0.2f * part) * life, gainAcross);
        }
        raster.line (gain, 1.5f, lighter (purple, 0.15f), life, gainAcross);
    }

    // thresholds: dotted lines behind their handles
    const auto all = lines();
    for (int i = (int) all.size(); --i >= 0;)
    {
        const auto& l = all[(size_t) i];
        const bool active = hover == i || dragged == i;
        const float from = pill (i).getRight() + 8.0f, to = w - 62.0f;
        for (size_t x = 0; x < columns; ++x)
        {
            const float px = raster.xAt ((int) x), phase = std::fmod (px, 4.8f);
            plain[x] = px > from && px < to ? clamp01 ((1.2f - std::abs (phase - 2.4f)) / raster.pixel() + 0.5f) : 0.0f;
        }
        std::fill (line.begin(), line.end(), yOf (l.db));
        raster.line (line, l.strong ? 1.2f : 1.0f, lighter (warm, active ? 0.3f : 0.0f), active ? 1.0f : l.strong ? 0.8f : 0.5f, plain);
    }
}

void DynamicsDisplay::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto warm = style::controlColour(), purple = style::reductionColour();
    const float w = (float) getWidth(), right = w - 54.0f;
    const auto s = proc.readSettings();
    const bool on = module == Module::gate ? s.gate.on : module == Module::deEsser ? s.ess.on : s.comp.on;
    if (raster.begin (g, *this)) render (s, on);
    raster.draw (g);

    for (float db = 0.0f; db > lowest(); db -= 12.0f)
        drawValue (g, juce::String (juce::roundToInt (db)), "", { right, yOf (db) - 8.0f, 42.0f, 16.0f }, 10.5f, juce::Justification::right, t.textFaint.brighter (0.2f));

    const auto all = lines();
    for (int i = (int) all.size(); --i >= 0;) drawGrip (g, pill (i), all[(size_t) i].text, hover == i || dragged == i);

    if (module == Module::deEsser)
    {
        // the band it listens to, on its own small frequency axis
        const auto r = ribbon();
        g.setColour (juce::Colour (0xff0e0d10).withAlpha (0.86f));
        g.fillRoundedRectangle (r, 7.6f);
        const float lo = ribbonX (s.ess.lowHz), hi = ribbonX (juce::jmax (s.ess.highHz, s.ess.lowHz * 1.05f));
        const juce::Rectangle<float> band (lo, r.getY(), hi - lo, r.getHeight());
        const float depth = clamp01 (-reduction / juce::jmax (1.0f, DeEsser::maxReductionDb (s.ess.intensity)));
        g.setColour (warm.withAlpha (hover == 12 ? 0.2f : 0.14f));
        g.fillRect (band);
        g.setColour (warm.withAlpha (0.13f));
        for (float f : { 0.25f, 0.5f, 0.75f }) g.fillRect (band.withY (r.getY() + r.getHeight() * f - 0.35f).withHeight (0.7f));
        if (depth > 0.0f)
        {
            g.setColour (purple.withAlpha (juce::jmin (0.65f, 0.95f * std::sqrt (depth))));
            g.fillRect (band);
        }
        g.setColour (warm);
        g.fillRect (band.withTop (r.getBottom() - 1.6f));
        g.setColour (juce::Colours::white.withAlpha (0.1f));
        g.drawRoundedRectangle (r.reduced (0.35f), 7.25f, 0.7f);
        g.setFont (st::fonts::medium (10.5f));
        for (float hz : { 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
        {
            const float x = ribbonX (hz);
            if (std::abs (x - lo) < 15.0f || std::abs (x - hi) < 15.0f) continue;
            g.setColour (hz > s.ess.lowHz && hz < s.ess.highHz ? t.text.withAlpha (0.9f) : t.textFaint);
            g.drawText (juce::String (juce::roundToInt (hz / 1000.0f)) + "k", juce::Rectangle<float> (36.0f, r.getHeight()).withCentre ({ juce::jlimit (r.getX() + 14.0f, r.getRight() - 16.0f, x), r.getCentreY() }),
                        juce::Justification::centred, false);
        }
        drawHandle (g, { lo, r.getCentreY() }, hover == 10 || hover == 12);
        drawHandle (g, { hi, r.getCentreY() }, hover == 11 || hover == 12);
    }

    if (module == Module::gate && ! (s.gate.openDb > limits::gateOff + 0.05f && on))
        drawTag (g, "Gate off", juce::Rectangle<float> (right - 96.0f, 12.0f, 84.0f, 22.0f), t.textDim);
}

//==============================================================================
namespace
{
    st::SpectrumAnalyzerOptions analyzerOptions()
    {
        st::SpectrumAnalyzerOptions o;
        o.nonConsuming = true;
        o.minHz = 18.0f;
        o.maxHz = 21000.0f;
        o.slopeDbPerOct = 3.6f;
        return o;
    }
    const juce::Identifier kEqRange { "eqRange" };
}

SpectrumDisplay::SpectrumDisplay (StVoxProcessor& p, Module m)
    : Display (p), module (m), before (p.preAnalyzer, analyzerOptions()), after (p.postAnalyzer, analyzerOptions())
{
    gainRange.snap (module == Module::eq ? getRange() : 15.0f);
}

SpectrumDisplay::~SpectrumDisplay() { stopListening(); }

float SpectrumDisplay::getRange() const { return (float) (double) proc.uiState.getProperty (kEqRange, 12.0); }
void SpectrumDisplay::setRange (float db) { proc.uiState.setProperty (kEqRange, db, nullptr); gainRange.setTarget (db); }

void SpectrumDisplay::selectBand (int b)
{
    b = juce::jlimit (0, (int) eqband::count - 1, b);
    if (b == selected) return;
    selected = b;
    if (onBandSelected) onBandSelected (b);
    refresh();
}

void SpectrumDisplay::shown (bool visible)
{
    if (visible) { before.clear(); after.clear(); }
    else stopListening();
}

void SpectrumDisplay::stopListening()
{
    if (! listening) return;
    listening = false;
    proc.getEngine().auditionBand.store (-1);
}

void SpectrumDisplay::tick (double dt)
{
    bool moves = after.update (dt);
    if (module != Module::saturation) moves = before.update (dt) || moves;
    if (module == Module::eq) gainRange.tick (dt, 12.0f);
    sweep += (float) dt;
    if (module == Module::shape)
    {
        for (int b = 0; b < Shape::kDynBands; ++b)
        {
            auto& shown = dyn[(size_t) b];
            const float v = proc.getEngine().shape.meterDynamics[(size_t) b].load(), was = shown;
            shown += (v - shown) * (1.0f - std::exp (-22.0f * (float) dt));
            if (std::abs (shown) < 0.005f) shown = 0.0f;
            moves = moves || std::abs (shown - was) > 0.002f;
        }
        const auto& shape = proc.getEngine().shape;
        const auto s = proc.readSettings().shape;
        const auto voice = shape.measured();
        moves = changed ({ s.on ? 1.0f : 0.0f, s.amount, s.tiltDb, (float) s.target, shape.hasMeasured() ? 1.0f : 0.0f, shape.isAnalysing() ? 1.0f : 0.0f,
                           std::accumulate (voice.begin(), voice.end(), 0.0f), voice[4], voice[15] }) || shape.isAnalysing() || moves;
    }
    if (module == Module::eq)
    {
        const auto eq = proc.readSettings().eq;
        // the bands as one number: equal settings give equal sums
        double sum = 0.0;
        int at = 1;
        for (const auto& b : eq.bands) for (double v : { b.on ? 1.0 : 0.0, (double) b.freq, (double) b.gainDb, (double) b.q, (double) b.slope }) sum += v * std::sqrt ((double) ++at);
        if (changed ({ eq.on ? 1.0f : 0.0f, eq.scale, (float) sum, (float) (sum - (double) (float) sum), gainRange.current, (float) selected, (float) hover })) { curveStale = true; moves = true; }
    }
    if (module == Module::saturation)
    {
        // the level at the saturator, from the tap behind it
        const uint32_t now = proc.postAnalyzer.getHistoryPosition();
        const int n = (int) juce::jmin<uint32_t> (now - lastPosition, 4096u);
        lastPosition = now;
        float peak = 0.0f;
        if (n > 0)
        {
            std::array<float, 4096> x;
            proc.postAnalyzer.readLatest (x.data(), n);
            const auto range = juce::FloatVectorOperations::findMinAndMax (x.data(), n);
            peak = juce::jmax (-range.getStart(), range.getEnd());
        }
        const float was = live;
        live = peak > live ? peak : live + (peak - live) * (1.0f - std::exp (-9.0f * (float) dt));
        if (live < 0.001f) live = 0.0f;
        const auto s = proc.readSettings().sat;
        moves = changed ({ s.on ? 1.0f : 0.0f, s.mix, s.drive, s.lowCut, (float) s.type }) || ! juce::exactlyEqual (was, live) || moves;
    }
    if (moves) refresh();
}

//==============================================================================
/** A response in dB over frequency as one y per column: worked out every 3 px, with a soft curve in between. */
void SpectrumDisplay::curve (const std::function<float (double hz)>& db, Columns& y)
{
    const auto r = plot();
    constexpr float step = 3.0f;
    const int n = (int) std::ceil (r.getWidth() / step) + 1;
    samples.resize ((size_t) n + 2);
    for (int i = 0; i < n; ++i) samples[(size_t) i + 1] = yOfGain (juce::jlimit (-60.0f, 60.0f, db (hzAt (r.getX() + step * (float) i))));
    samples.front() = samples[1];
    samples.back() = samples[(size_t) n];
    y.resize ((size_t) raster.size());
    for (size_t c = 0; c < y.size(); ++c)
    {
        const float at = juce::jlimit (0.0f, (float) n - 1.001f, (raster.xAt ((int) c) - r.getX()) / step);
        const size_t k = (size_t) at;
        const float f = at - (float) k, p0 = samples[k], p1 = samples[k + 1], p2 = samples[k + 2], p3 = samples[juce::jmin (k + 3, (size_t) n + 1)];
        y[c] = p1 + 0.5f * f * (p2 - p0 + f * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + f * (3.0f * (p1 - p2) + p3 - p0)));
    }
}

/** The analyser's line, read off at every column. */
void SpectrumDisplay::readSpectrum (const st::SpectrumAnalyzer& analyzer, Columns& y) const
{
    const juce::Rectangle<float> r (0.0f, 8.0f, (float) getWidth(), (float) getHeight() + 30.0f);
    y.assign ((size_t) raster.size(), r.getBottom());
    const auto path = analyzer.createPath (r, -96.0f, -8.0f, 20.0f, 20000.0f, false);
    for (juce::PathFlatteningIterator i (path, {}, 0.2f); i.next();)
        for (int c = juce::jmax (0, (int) (i.x1 / raster.pixel()) - 1); c < raster.size() && raster.xAt (c) <= i.x2; ++c)
            if (const float x = raster.xAt (c); x >= i.x1) y[(size_t) c] = juce::jmap (x, i.x1, i.x2, i.y1, i.y2);
}

void SpectrumDisplay::renderSpectrum (const EngineSettings& s, bool on)
{
    const auto grey = st::Theme::get().spectrum;
    const auto columns = (size_t) raster.size();
    const float bottom = (float) getHeight();
    readSpectrum (after, level);
    zero.assign (columns, bottom + 6.0f);
    auto draw = [&] (juce::Colour c, float strength)
    {
        raster.body (level, zero, c, 0.34f * strength, 20.0f, 0.06f * strength, bottom, across);
        static constexpr float lean[] = { 0.16f, 0.36f, 0.6f }, alpha[] = { 0.16f, 0.11f, 0.07f };
        for (int k = 0; k < 3; ++k)
        {
            threads.resize (columns);
            for (size_t i = 0; i < columns; ++i) threads[i] = level[i] + (bottom - level[i]) * lean[k];
            raster.line (threads, 0.7f, c, alpha[k] * strength, across);
        }
        raster.line (level, 0.9f, c, 0.5f * strength, across);
    };
    if (module == Module::saturation && on && s.sat.mix > 0.001f)
    {
        // grey where the voice stays clean; purple, by the mix, where harmonics are added
        const float cut = s.sat.lowCut > 20.5f ? xOf (s.sat.lowCut) : -10.0f, share = 0.35f + 0.65f * std::sqrt (s.sat.mix);
        const auto whole = across;
        for (size_t i = 0; i < columns; ++i) across[i] = whole[i] * (1.0f - share * clamp01 ((raster.xAt ((int) i) - cut) / 6.0f + 0.5f));
        draw (grey, 0.7f);
        for (size_t i = 0; i < columns; ++i) across[i] = whole[i] - across[i];
        draw (style::moduleColour (module), 1.5f);
        across = whole;
        return;
    }
    draw (grey, on ? 0.7f : 0.4f);
    if (module == Module::saturation) return;
    readSpectrum (before, threads);
    raster.line (threads, 0.7f, grey, on ? 0.22f : 0.12f, across);
}

void SpectrumDisplay::renderCurve (const Columns& y, juce::Colour c, float strength)
{
    const auto columns = (size_t) raster.size();
    const float middle = yOfGain (0.0f);
    level.resize (columns);
    threads.resize (columns);
    for (size_t i = 0; i < columns; ++i) { level[i] = juce::jmin (y[i], middle); threads[i] = juce::jmax (y[i], middle); }
    raster.body (level, threads, c, 0.15f * strength, 0.0f, 0.15f * strength, 1.0f, across);
    for (float part : { 0.33f, 0.66f })
    {
        for (size_t i = 0; i < columns; ++i) threads[i] = middle + (y[i] - middle) * part;
        raster.line (threads, 0.7f, c, 0.24f * strength, across);
    }
    raster.glow (y, 4.5f, 4.0f, c, 0.22f * strength, across);
    raster.line (y, 1.8f, lighter (c, 0.15f), strength, across);
}

void SpectrumDisplay::render (const EngineSettings& s, bool on)
{
    const float tall = (float) getHeight(), w = (float) getWidth();
    const auto columns = (size_t) raster.size();
    raster.backdrop ([tall] (float y) { return screenAt (y / tall); });
    for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 }) raster.upright (xOf (hz), 22.0f, tall, 0.05f);
    if (module != Module::saturation)
    {
        across.resize (columns);
        for (size_t i = 0; i < columns; ++i) { const float x = raster.xAt ((int) i); across[i] = clamp01 (4.0f * juce::jmin (x, w - 46.0f - x) / w); }
        const float step = gainRange.current > 18.0f ? 12.0f : 6.0f;
        for (float db = -24.0f; db <= 24.0f; db += step)
        {
            if (std::abs (db) > gainRange.current - 1.0f) continue;
            zero.assign (columns, yOfGain (db));
            raster.line (zero, 0.7f, juce::Colours::white, juce::approximatelyEqual (db, 0.0f) ? 0.14f : 0.05f, across);
        }
    }
    across.assign (columns, 1.0f);
    renderSpectrum (s, on);
    if (module == Module::shape) renderShape (s, on);
    else if (module == Module::eq) renderEq (s, on);
    else if (s.sat.lowCut > 20.5f || hover == 0 || dragged == 0)
    {
        // what stays clean lies back in the dark
        const float x = xOf (s.sat.lowCut);
        level.assign (columns, -4.0f);
        zero.assign (columns, tall + 4.0f);
        for (size_t i = 0; i < columns; ++i) { const float at = raster.xAt ((int) i); across[i] = at < x ? 0.5f - 0.28f * at / x : 0.0f; }
        raster.body (level, zero, st::Theme::get().bg0, 1.0f, 0.0f, 1.0f, tall, across);
    }
}

void SpectrumDisplay::renderEq (const EngineSettings& s, bool on)
{
    const auto c = style::moduleColour (Module::eq);
    const auto& bands = s.eq.bands;
    const auto columns = (size_t) raster.size();
    const int front = hover >= 0 && hover < eqband::count ? hover : selected;
    const auto& band = bands[(size_t) front];
    const bool own = band.on && (eqband::isCut (front) || std::abs (band.gainDb * s.eq.scale) >= 0.05f);
    if (curveStale || curveY.size() != columns)
    {
        curveStale = false;
        curve ([&] (double hz)
        {
            double db = 0.0;
            for (int b = 0; b < eqband::count; ++b) if (bands[(size_t) b].on) db += VocalEq::magnitudeDb (b, bands[(size_t) b], s.eq.scale, hz);
            return (float) db;
        }, curveY);
        if (own) curve ([&] (double hz) { return (float) VocalEq::magnitudeDb (front, band, s.eq.scale, hz); }, other);
    }
    if (own && other.size() == columns)
    {
        // what the band in hand does on its own
        const float middle = yOfGain (0.0f);
        level.resize (columns);
        threads.resize (columns);
        for (size_t i = 0; i < columns; ++i) { level[i] = juce::jmin (other[i], middle); threads[i] = juce::jmax (other[i], middle); }
        raster.body (level, threads, c, 0.12f, 0.0f, 0.12f, 1.0f, across);
        raster.line (other, 0.7f, c, 0.35f, across);
    }
    renderCurve (curveY, c, on ? 1.0f : 0.4f);
}

void SpectrumDisplay::renderShape (const EngineSettings& settings, bool on)
{
    const auto& t = st::Theme::get();
    auto& shape = proc.getEngine().shape;
    const auto& s = settings.shape;
    const float w = (float) getWidth();
    const bool known = shape.hasMeasured();
    const auto voice = shape.measured();
    const auto columns = (size_t) raster.size();

    // the voice as it was measured and where it should go (levels relative to each other, +-15 dB around their mean)
    const auto target = known ? ShapeTargets::fitted (s.target, voice) : ShapeTargets::curve (s.target);
    float mean = 0.0f;
    for (int b = 3; b < 20; ++b) mean += target[(size_t) b] / 17.0f;
    auto levels = [&] (const ShapeCurve& c)
    {
        curve ([&] (double hz) { return (Shape::curveAt (c, juce::jlimit (70.0, 17500.0, hz)) - mean) * 0.62f - 1.0f; }, other);
    };
    Columns sides (columns);
    for (size_t i = 0; i < columns; ++i) { const float x = raster.xAt ((int) i); sides[i] = clamp01 ((juce::jmin (x, w - x) - 20.0f) / (0.2f * w)); }
    if (known)
    {
        levels (voice);
        raster.line (other, 1.3f, t.spectrum, 0.6f, sides);
    }
    levels (target);
    for (size_t i = 0; i < columns; ++i) sides[i] *= clamp01 ((2.6f - std::abs (std::fmod (raster.xAt ((int) i), 10.0f) - 5.0f)) / raster.pixel() + 0.5f);
    raster.line (other, 1.3f, t.accent, 0.75f, sides);

    // the correction, with what Dynamics does on top right now
    const auto purple = style::moduleColour (Module::shape);
    const auto eqCurve = Shape::correction (voice, known, s);
    curve ([&] (double hz) { return Shape::curveAt (eqCurve, hz); }, curveY);
    float busiest = 0.0f;
    for (float v : dyn) busiest = juce::jmax (busiest, std::abs (v));
    if (busiest > 0.1f)
    {
        curve ([&] (double hz)
        {
            const double pos = juce::jlimit (0.0, (double) (Shape::kDynBands - 1), (Shape::kDynBands - 1) * std::log (hz / 60.0) / std::log (300.0));
            const int i = juce::jmin ((int) pos, Shape::kDynBands - 2);
            const float f = (float) (pos - i);
            return Shape::curveAt (eqCurve, hz) + dyn[(size_t) i] + f * (dyn[(size_t) i + 1] - dyn[(size_t) i]);
        }, other);
        level.resize (columns);
        threads.resize (columns);
        for (size_t i = 0; i < columns; ++i)
        {
            level[i] = juce::jmin (other[i], curveY[i]);
            threads[i] = juce::jmax (other[i], curveY[i]);
            sides[i] = clamp01 (0.5f * (threads[i] - level[i]));
        }
        raster.body (level, threads, purple, 0.42f, 0.0f, 0.42f, 1.0f, sides);
        raster.line (other, 0.9f, lighter (purple, 0.35f), 0.85f, sides);
    }
    renderCurve (curveY, purple, on ? 1.2f : 0.4f);
}

//==============================================================================
/** The numbers of the two axes. */
void SpectrumDisplay::paintGrid (juce::Graphics& g, bool gains) const
{
    const auto& t = st::Theme::get();
    g.setFont (st::fonts::medium (10.5f));
    g.setColour (t.textFaint);
    for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
        g.drawText (hz >= 1000.0 ? juce::String (juce::roundToInt (hz / 1000.0)) + "k" : juce::String (juce::roundToInt (hz)),
                    juce::Rectangle<float> (40.0f, 12.0f).withCentre ({ xOf (hz), 14.0f }), juce::Justification::centred, false);
    if (! gains) return;
    const float step = gainRange.current > 18.0f ? 12.0f : 6.0f;
    for (float db = -24.0f; db <= 24.0f; db += step)
        if (std::abs (db) <= gainRange.current - 1.0f)
            drawValue (g, (db > 0.0f ? "+" : "") + juce::String (juce::roundToInt (db)), "", { plot().getRight() - 42.0f, yOfGain (db) - 8.0f, 32.0f, 16.0f }, 10.5f, juce::Justification::right, t.textFaint);
}

void SpectrumDisplay::paint (juce::Graphics& g)
{
    const auto s = proc.readSettings();
    const bool on = module == Module::shape ? s.shape.on : module == Module::eq ? s.eq.on : s.sat.on;
    if (raster.begin (g, *this)) render (s, on);
    raster.draw (g);
    paintGrid (g, module != Module::saturation);
    if (module == Module::shape) paintShape (g);
    else if (module == Module::eq) paintEq (g);
    else paintSaturation (g);
}

//==============================================================================
void SpectrumDisplay::paintShape (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto purple = style::moduleColour (Module::shape);
    const auto& shape = proc.getEngine().shape;
    const bool known = shape.hasMeasured(), busy = shape.isAnalysing();
    if (known && ! busy)
    {
        // legend
        float x = 24.0f;
        const float y = floor - 22.0f;
        struct Entry { const char* name; juce::Colour colour; bool dashed; };
        for (const auto& e : { Entry { "Your voice", t.spectrum, false }, Entry { "Target", t.accent, true }, Entry { "Correction", lighter (purple, 0.15f), false } })
        {
            g.setColour (e.colour.withAlpha (0.9f));
            if (e.dashed) for (float d : { 0.0f, 7.0f }) g.fillRoundedRectangle (x + d, y - 0.8f, 5.0f, 1.6f, 0.8f);
            else g.fillRoundedRectangle (x, y - 0.8f, 12.0f, 1.6f, 0.8f);
            g.setColour (t.textDim);
            g.setFont (st::fonts::medium (11.0f));
            g.drawText (e.name, juce::Rectangle<float> (x + 18.0f, y - 8.0f, 80.0f, 16.0f), juce::Justification::centredLeft, false);
            x += 30.0f + st::fonts::stringWidth (st::fonts::medium (11.0f), e.name) + 8.0f;
        }
    }

    const juce::Rectangle<float> middle (0.0f, 40.0f, (float) getWidth(), floor - 80.0f);
    if (busy)
    {
        const float progress = shape.progress();
        drawHint (g, progress < 0.02f ? "Sing or play your vocal" : "Listening to your voice", "About ten seconds of singing is enough; pauses don't count", middle);
        const auto bar = juce::Rectangle<float> (260.0f, 4.0f).withCentre ({ middle.getCentreX(), middle.getCentreY() + 38.0f });
        g.setColour (juce::Colour (0xff0a090c).withAlpha (0.8f));
        g.fillRoundedRectangle (bar, 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.drawRoundedRectangle (bar.expanded (0.35f), 2.3f, 0.7f);
        const auto done = bar.withWidth (juce::jmax (4.0f, bar.getWidth() * progress));
        const float end = done.getRight() - 2.0f, light = 0.5f + 0.5f * std::sin (sweep * 4.0f);
        g.setGradientFill (juce::ColourGradient (purple.withAlpha (0.2f + 0.25f * light), end, bar.getCentreY(), purple.withAlpha (0.0f), end + 12.0f, bar.getCentreY(), true));
        g.fillEllipse (juce::Rectangle<float> (24.0f, 24.0f).withCentre ({ end, bar.getCentreY() }));
        g.setColour (lighter (purple, 0.1f + 0.2f * light));
        g.fillRoundedRectangle (done, 2.0f);
    }
    else if (! known)
        drawHint (g, "Let Shape hear the voice", "Press Analyze and play the vocal: Shape works out the EQ that brings it to the target", middle);
}

//==============================================================================
juce::Point<float> SpectrumDisplay::handle (int b, const EngineSettings& s) const
{
    const auto& band = s.eq.bands[(size_t) b];
    float db = eqband::isCut (b) ? 0.0f : band.gainDb * s.eq.scale;
    return { xOf (band.freq), yOfGain (juce::jlimit (-gainRange.current * 1.04f, gainRange.current * 1.04f, db)) };
}

juce::Rectangle<float> SpectrumDisplay::listenButton (const EngineSettings& s) const
{
    return juce::Rectangle<float> (22.0f, 22.0f).withCentre (handle (selected, s).translated (0.0f, 25.0f));
}

int SpectrumDisplay::bandAt (juce::Point<float> p) const
{
    const auto s = proc.readSettings();
    int best = -1;
    float nearest = 16.0f;
    for (int b = 0; b < eqband::count; ++b)
        if (const float d = handle (b, s).getDistanceFrom (p) - (b == selected ? 3.0f : 0.0f); d < nearest) { nearest = d; best = b; }
    return best;
}

void SpectrumDisplay::paintEq (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto s = proc.readSettings();
    const auto warm = style::moduleColour (Module::eq);

    // ring points with their number; the selected one is filled
    for (int pass = 0; pass < 2; ++pass)
        for (int b = 0; b < eqband::count; ++b)
        {
            const bool sel = b == selected, over = b == hover || b == dragged, on = s.eq.bands[(size_t) b].on;
            if ((pass == 1) != (sel || over)) continue;
            const auto c = handle (b, s);
            const float r = 3.6f + (sel ? 1.2f : 0.0f) + (over ? 0.8f : 0.0f), there = on || sel || over ? 1.0f : 0.5f;
            auto circle = [c] (float radius) { return juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (c); };
            if (sel || over)
            {
                g.setColour (warm.withAlpha (over ? 0.22f : 0.15f));
                g.fillEllipse (circle (r + 4.0f));
            }
            g.setColour (juce::Colour (0xff131216).withAlpha (0.8f));
            g.fillEllipse (circle (r + 1.3f));
            g.setColour (sel && on ? lighter (warm, 0.1f) : juce::Colour (0xff19181c));
            g.fillEllipse (circle (r));
            g.setColour (lighter (warm, 0.3f).withAlpha (there));
            g.drawEllipse (circle (r), 1.3f);
            g.setFont (st::fonts::semibold (10.5f));
            g.setColour (sel || over ? t.text : (on ? t.textDim : t.textFaint.withAlpha (0.7f)));
            // above the point, or below it where the curve would run through the number
            const auto column = (size_t) juce::jmax (0, (int) (c.x / raster.pixel()));
            const bool crossed = ! sel && column < curveY.size() && std::abs (curveY[column] - (c.y - r - 9.0f)) < 8.0f;
            g.drawText (juce::String (b + 1), juce::Rectangle<float> (16.0f, 12.0f).withCentre ({ c.x, c.y + (crossed ? r + 9.0f : -r - 9.0f) }), juce::Justification::centred, false);
        }

    // what the selected (or hovered) band does, and its listen button
    const int shownBand = hover >= 0 && hover < eqband::count ? hover : selected;
    if (hover >= 0 || dragged >= 0)
    {
        const auto& band = s.eq.bands[(size_t) shownBand];
        const auto c = handle (shownBand, s);
        static const char* slopes[] = { "6 dB/oct", "12 dB/oct", "24 dB/oct", "48 dB/oct" };
        const auto text = st::params::formatHz (band.freq) + (eqband::isCut (shownBand) ? juce::String ("   ") + slopes[band.slope]
                                                                                         : "   " + st::params::formatDb (band.gainDb * s.eq.scale, 1) + "   Q " + juce::String (band.q, 2))
                          + (band.on ? "" : "   off");
        const float w = st::fonts::stringWidth (st::fonts::semibold (11.5f), text) + 22.0f;
        const float above = c.y - 46.0f < 24.0f ? (shownBand == selected ? 52.0f : 26.0f) : -34.0f;
        drawTag (g, text, juce::Rectangle<float> (w, 21.0f).withCentre ({ juce::jlimit (w * 0.5f + 8.0f, (float) getWidth() - w * 0.5f - 8.0f, c.x), c.y + above }), t.text);
    }
    if (hover == selected || hover == 100 || listening)
    {
        const auto lb = listenButton (s);
        g.setColour (t.bg1.withAlpha (0.9f));
        g.fillEllipse (lb);
        g.setColour (listening ? style::liveColour().withAlpha (0.8f) : juce::Colours::white.withAlpha (0.12f));
        g.drawEllipse (lb.reduced (0.4f), 0.8f);
        st::icons::draw (g, st::icons::Icon::headphones, lb.reduced (4.5f), listening ? lighter (style::liveColour(), 0.2f) : t.text.withAlpha (hover == 100 ? 1.0f : 0.7f), 1.8f);
    }
}

//==============================================================================
void SpectrumDisplay::paintSaturation (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto warm = style::controlColour(), purple = style::moduleColour (Module::saturation);
    const auto s = proc.readSettings().sat;

    // below the low cut the voice stays clean
    if (s.lowCut > 20.5f || hover == 0 || dragged == 0)
    {
        const float x = xOf (s.lowCut);
        const bool active = hover == 0 || dragged == 0;
        st::paint::fadedLine (g, { x, 22.0f }, { x, (float) getHeight() }, warm.withAlpha (active ? 1.0f : 0.7f), 1.2f, 0.2f);
        drawHandle (g, { x, floor * 0.5f }, active);
        drawTag (g, s.lowCut <= 20.5f ? "Low Cut" : "Clean below " + st::params::formatHz (s.lowCut),
                 juce::Rectangle<float> (138.0f, 20.0f).withPosition (juce::jlimit (8.0f, (float) getWidth() - 146.0f, x + 10.0f), floor - 40.0f), t.textDim, 11.2f);
    }

    // the transfer curve: in from the left, out upward, with the voice riding on it
    const float size = juce::jmin (270.0f, (float) getHeight() - 52.0f);
    const auto box = juce::Rectangle<float> (size, size).withPosition ((float) getWidth() - size - 18.0f, 32.0f);
    g.setColour (juce::Colour (0xff151418).withAlpha (0.75f));
    g.fillRoundedRectangle (box, 13.8f);
    style::paintCard (g, box, 13.8f, warm, 0.0f);
    const auto in = box.reduced (18.0f);
    st::paint::fadedLine (g, { in.getX(), in.getCentreY() }, { in.getRight(), in.getCentreY() }, juce::Colours::white.withAlpha (0.12f), 0.8f, 0.3f);
    st::paint::fadedLine (g, { in.getCentreX(), in.getY() }, { in.getCentreX(), in.getBottom() }, juce::Colours::white.withAlpha (0.12f), 0.8f, 0.3f);
    auto at = [&] (float x)
    {
        const float wet = Saturation::shape (s.type, s.drive, x);
        const float y = x + s.mix * (wet - x);
        return juce::Point<float> (in.getCentreX() + 0.5f * in.getWidth() * x, in.getCentreY() - 0.5f * in.getHeight() * juce::jlimit (-1.0f, 1.0f, y));
    };
    auto straight = [&] (float x) { return juce::Point<float> (in.getCentreX() + 0.5f * in.getWidth() * x, in.getCentreY() - 0.5f * in.getHeight() * x); };
    const float life = s.on ? 1.0f : 0.4f;
    juce::Path shaped, bend;
    for (int i = 0; i <= 120; ++i)
    {
        const auto p = at (-1.0f + (float) i / 60.0f);
        if (i == 0) shaped.startNewSubPath (p); else shaped.lineTo (p);
    }
    bend = shaped;
    bend.lineTo (straight (1.0f));
    bend.lineTo (straight (-1.0f));
    bend.closeSubPath();
    g.setColour (purple.withAlpha (0.2f * life));                 // how far the curve bends away from the straight line
    g.fillPath (bend);
    for (int i = 0; i < 40; ++i)
    {
        const float f = -1.0f + (float) i * 0.05f;
        g.setColour (warm.withAlpha (0.3f));
        g.drawLine ({ straight (f + 0.013f), straight (f + 0.037f) }, 0.9f);
    }
    const juce::PathStrokeType fine (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour (lighter (warm, 0.15f).withAlpha (life));
    g.strokePath (shaped, fine);
    const float now = juce::jlimit (0.0f, 1.0f, live);
    if (now > 0.003f)
    {
        juce::Path hot;
        for (int i = 0; i <= 80; ++i)
        {
            const auto p = at (now * (-1.0f + (float) i / 40.0f));
            if (i == 0) hot.startNewSubPath (p); else hot.lineTo (p);
        }
        for (const auto& [wide, alpha] : { std::pair (8.0f, 0.1f), std::pair (5.0f, 0.16f), std::pair (2.4f, 1.0f) })
        {
            g.setColour (lighter (purple, 0.1f).withAlpha (alpha));
            g.strokePath (hot, juce::PathStrokeType (wide, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        for (float x : { -now, now })
        {
            const auto p = at (x);
            g.setColour (juce::Colour (0xff19181c));
            g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (p));
            g.setColour (lighter (warm, 0.3f));
            g.drawEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (p), 1.25f);
        }
    }
    g.setFont (st::fonts::medium (10.5f));
    g.setColour (t.textFaint);
    g.drawText ("In", juce::Rectangle<float> (24.0f, 12.0f).withCentre ({ in.getRight() - 6.0f, in.getCentreY() + 10.0f }), juce::Justification::centred, false);
    g.drawText ("Out", juce::Rectangle<float> (28.0f, 12.0f).withCentre ({ in.getCentreX() + 17.0f, in.getY() + 5.0f }), juce::Justification::centred, false);
}

//==============================================================================
void SpectrumDisplay::mouseMove (const juce::MouseEvent& e)
{
    int now = -1;
    if (module == Module::eq && e.position.y < floor + 20.0f)
    {
        now = bandAt (e.position);
        if (now < 0 && (hover == selected || hover == 100) && listenButton (proc.readSettings()).expanded (6.0f).contains (e.position)) now = 100;
    }
    else if (module == Module::saturation && e.position.y < floor && std::abs (e.position.x - xOf (raw (proc, ids::satLowCut))) < 7.0f) now = 0;
    if (now == hover) return;
    hover = now;
    setMouseCursor (now < 0 ? juce::MouseCursor::NormalCursor : module == Module::saturation ? juce::MouseCursor::LeftRightResizeCursor
                    : now == 100 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
    setTooltip (now < 0 ? juce::String() : now == 100 ? "Hold to hear only this band's range" : module == Module::saturation ? "Low Cut: below this the voice stays clean"
                : eqband::name (now) + ": drag to change, wheel for " + (eqband::isCut (now) ? "slope" : "Q") + ", double-click to reset, right-click for options");
    refresh();
}

void SpectrumDisplay::mouseExit (const juce::MouseEvent&) { if (dragged < 0) { hover = -1; refresh(); } }

void SpectrumDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (module == Module::saturation)
    {
        if (hover != 0) return;
        dragged = 0;
        freqEdit = std::make_unique<juce::ParameterAttachment> (proc.param (ids::satLowCut), [] (float) {}, &proc.undoManager);
        freqEdit->beginGesture();
        grab = { xOf (raw (proc, ids::satLowCut)) - e.position.x, 0.0f };
        return;
    }
    if (module != Module::eq || e.position.y > floor + 20.0f) return;
    if (hover == 100 && listenButton (proc.readSettings()).expanded (6.0f).contains (e.position))
    {
        listening = true;
        proc.getEngine().auditionBand.store (selected);
        refresh();
        return;
    }
    const int b = bandAt (e.position);
    if (b < 0) { if (e.mods.isPopupMenu()) showBandMenu (-1); return; }
    selectBand (b);
    if (e.mods.isPopupMenu()) { showBandMenu (b); return; }
    if (e.mods.isAltDown())
    {
        setParams (proc, "EQ " + eqband::name (b), { { ids::eq (b, "on"), isOn (proc, ids::eq (b, "on")) ? 0.0f : 1.0f } });
        return;
    }
    dragged = b;
    moved = false;
    grab = handle (b, proc.readSettings()) - e.position;
}

void SpectrumDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged < 0) return;
    if (module == Module::saturation) { freqEdit->setValueAsPartOfGesture ((float) hzAt (e.position.x + grab.x)); return; }
    if (! moved)
    {
        if (e.getDistanceFromDragStart() < 2) return;
        moved = true;
        freqEdit = std::make_unique<juce::ParameterAttachment> (proc.param (ids::eq (dragged, "freq")), [] (float) {}, &proc.undoManager);
        freqEdit->beginGesture();
        if (! eqband::isCut (dragged))
        {
            gainEdit = std::make_unique<juce::ParameterAttachment> (proc.param (ids::eq (dragged, "gain")), [] (float) {}, &proc.undoManager);
            gainEdit->beginGesture();
        }
        if (! isOn (proc, ids::eq (dragged, "on")))      // moving a band that is off switches it on
        {
            auto& p = proc.param (ids::eq (dragged, "on"));
            p.beginChangeGesture();
            p.setValueNotifyingHost (1.0f);
            p.endChangeGesture();
        }
    }
    const auto p = e.position + grab;
    freqEdit->setValueAsPartOfGesture (juce::jlimit (20.0f, 20000.0f, (float) hzAt (p.x)));
    if (gainEdit != nullptr)
    {
        const float scale = juce::jmax (0.05f, raw (proc, ids::eqScale) * 0.01f);
        gainEdit->setValueAsPartOfGesture (juce::jlimit (-24.0f, 24.0f, juce::jlimit (-gainRange.current, gainRange.current, gainAt (p.y)) / scale));
    }
}

void SpectrumDisplay::mouseUp (const juce::MouseEvent& e)
{
    stopListening();
    if (freqEdit != nullptr) freqEdit->endGesture();
    if (gainEdit != nullptr) gainEdit->endGesture();
    if (dragged >= 0 && module == Module::eq && moved) proc.undoManager.setCurrentTransactionName ("EQ " + eqband::name (dragged));
    freqEdit.reset();
    gainEdit.reset();
    dragged = -1;
    mouseMove (e);
    refresh();
}

void SpectrumDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (module == Module::saturation)
    {
        if (hover == 0) setParams (proc, "Saturation Low Cut", { { ids::satLowCut, 20.0f } });
        return;
    }
    if (module != Module::eq) return;
    const int b = bandAt (e.position);
    if (b < 0) return;
    if (eqband::isCut (b)) setParams (proc, "EQ " + eqband::name (b), { { ids::eq (b, "on"), isOn (proc, ids::eq (b, "on")) ? 0.0f : 1.0f } });
    else setParams (proc, "EQ " + eqband::name (b) + " Gain  0 dB", { { ids::eq (b, "gain"), 0.0f } });
}

void SpectrumDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (module != Module::eq || juce::exactlyEqual (w.deltaY, 0.0f)) return;
    const int b = bandAt (e.position);
    if (b < 0) return;
    selectBand (b);
    if (eqband::isCut (b))
    {
        const int slope = juce::jlimit (0, 3, choice (proc, ids::eq (b, "slope")) + (w.deltaY > 0.0f ? 1 : -1));
        setParams (proc, "EQ " + eqband::name (b) + " Slope", { { ids::eq (b, "slope"), (float) slope } });
    }
    else
    {
        auto& p = proc.param (ids::eq (b, "q"));
        setParams (proc, "EQ " + eqband::name (b) + " Q", { { ids::eq (b, "q"), p.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, p.getValue() + w.deltaY * 0.2f)) } });
    }
}

void SpectrumDisplay::showBandMenu (int b)
{
    juce::PopupMenu m;
    const bool on = b >= 0 && isOn (proc, ids::eq (b, "on"));
    if (b >= 0)
    {
        m.addSectionHeader (eqband::name (b));
        m.addItem (1, "Band on", true, on);
    }
    if (b >= 0 && eqband::isCut (b))
    {
        m.addSeparator();
        static const char* slopes[] = { "6 dB/oct", "12 dB/oct", "24 dB/oct", "48 dB/oct" };
        for (int i = 0; i < 4; ++i) m.addItem (10 + i, slopes[i], true, choice (proc, ids::eq (b, "slope")) == i);
    }
    if (b >= 0)
    {
        m.addSeparator();
        m.addItem (2, "Reset band");
        m.addSeparator();
    }
    juce::PopupMenu zoom;
    for (int db : { 12, 24 }) zoom.addItem (100 + db, juce::String::fromUTF8 ("\xc2\xb1") + juce::String (db) + " dB", true, juce::roundToInt (getRange()) == db);
    m.addSubMenu ("Display range", zoom);
    st::showMenu (m, this, [safe = juce::Component::SafePointer<SpectrumDisplay> (this), b, on] (int id)
    {
        if (safe == nullptr || id <= 0) return;
        if (id > 100) { safe->setRange ((float) (id - 100)); return; }
        auto& p = safe->proc;
        const auto name = "EQ " + eqband::name (b);
        auto def = [&p] (const juce::String& pid) { auto& prm = p.param (pid); return prm.convertFrom0to1 (prm.getDefaultValue()); };
        if (id == 1) setParams (p, name, { { ids::eq (b, "on"), on ? 0.0f : 1.0f } });
        else if (id >= 10) setParams (p, name + " Slope", { { ids::eq (b, "slope"), (float) (id - 10) } });
        else setParams (p, name + " reset", { { ids::eq (b, "on"), def (ids::eq (b, "on")) }, { ids::eq (b, "freq"), def (ids::eq (b, "freq")) },
                                              { ids::eq (b, "gain"), 0.0f }, { ids::eq (b, "q"), def (ids::eq (b, "q")) } });
    }, true);
}

} // namespace stvox
