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
bool Display::changed (std::initializer_list<float> state, int group)
{
    auto& last = lastState[(size_t) group];
    if (std::equal (state.begin(), state.end(), last.begin(), last.end())) return false;
    last = state;
    return true;
}

void Display::repaintMoving()
{
    // The picture is written ahead of being drawn, so that only the part that moves has to be drawn again. Not for ever, though:
    // a window that is hidden is never drawn.
    unseen = raster.wasShown() ? 0 : unseen + 1;
    if (! raster.isReady() || unseen > 3) { refresh(); return; }
    const auto before = raster.movingArea();
    render();
    repaint (before.getUnion (raster.movingArea()));
}

void Display::paintRaster (juce::Graphics& g)
{
    if (raster.begin (g, *this)) render();
    raster.draw (g);
}

//==============================================================================
PitchDisplay::PitchDisplay (StVoxProcessor& p) : Display (p), reader (p.getEngine().tune.history, 2048)
{
    centre.snap (middle);
}

void PitchDisplay::shown (bool visible)
{
    Display::shown (visible);
    proc.getEngine().watchPitch.store (visible);
}

void PitchDisplay::tick (double dt)
{
    const int fresh = reader.update();
    const double pos = scroll.update (dt, reader.end(), reader.getFrameRate());
    for (int i = juce::jmin (fresh, reader.size()); --i >= 0;) if (reader.get (i).inDb > 1.0f) lastVoiced = (int64_t) reader.end() - 1 - i;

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
    // the notes glide on in steps too small to see (1/16 of a pixel), or their last bit of the way would redraw everything for seconds
    if (std::abs (centre.current - middle) * rowHeight() > 1.0f / 32.0f || juce::exactlyEqual (centre.current, centre.target)) middle = centre.current;

    if (changed ({ middle, (float) proc.getScaleMask(), raw (proc, ids::root), raw (proc, ids::scale), raw (proc, ids::tuneOn), raw (proc, ids::correctionOn) })) { refresh(); return; }

    // without a voice in the picture nothing in it moves, though the time goes on
    const bool before = traces;
    traces = lastVoiced >= 0 && (double) lastVoiced > pos - (double) ((float) getWidth() - tagWidth - keyWidth) * framesPerPixel() - 4.0;
    if ((traces || before) && changed ({ (float) std::floor (pos), (float) (pos - std::floor (pos)), traces ? 1.0f : 0.0f }, 1)) repaintMoving();
    if (const int key = soundingKey(); changed ({ (float) key, key >= 0 ? juce::jmin (1.0f, presence.current) : 0.0f }, 2)) repaint (keyArea());
    const auto now = presence.current > 0.02f && tagY > 0.0f ? tag().expanded (1.0f).getSmallestIntegerContainer() : juce::Rectangle<int>();
    if (now != lastTag || ! juce::exactlyEqual (presence.current, tagPresence) || ! juce::exactlyEqual (tagY, lastTagY) || note != lastNote)
    {
        repaint (now.getUnion (lastTag));
        lastTag = now;
        lastTagY = tagY;
        tagPresence = presence.current;
        lastNote = note;
    }
}

int PitchDisplay::noteAt (juce::Point<float> p) const
{
    if (p.x > keyWidth || p.y > floor) return -1;
    return juce::roundToInt (middle - (p.y - 10.0f - (floor - 10.0f) * 0.5f) / rowHeight());
}

void PitchDisplay::mouseMove (const juce::MouseEvent& e)
{
    setHover (noteAt (e.position));
}

void PitchDisplay::setHover (int n)
{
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

void PitchDisplay::render()
{
    const bool on = isOn (proc, ids::tuneOn) && isOn (proc, ids::correctionOn);
    const auto warm = style::leadColour(), purple = style::liveColour();
    const float w = (float) getWidth(), h = rowHeight(), tall = (float) getHeight();
    const auto mask = proc.getScaleMask();
    const int root = choice (proc, ids::root);
    const bool hasRoot = proc.getScale() != Scale::chromatic && proc.getScale() != Scale::custom;

    // the rows of the scale, the root's a little lighter
    const float px = raster.pixel();
    if (raster.ground ({ middle, (float) mask, hasRoot ? (float) root : -1.0f, floor }))
        raster.backdrop ([tall] (float y) { return screenAt (y / tall); }, keyWidth, [&] (float y)
        {
            const auto base = screenAt (y / tall);
            const int n = juce::roundToInt (middle - (y - 10.0f - (floor - 10.0f) * 0.5f) / h);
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
    const double perPixel = framesPerPixel();
    auto xOf = [&] (double frame) { return right - (float) ((pos - frame) / perPixel); };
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
            const float at = juce::jlimit (0.0f, (float) (n - 1), (float) (pos - (double) (right - x) * perPixel - (double) first));
            const size_t k = juce::jmin ((size_t) at, n > 1 ? n - 2 : 0), k1 = juce::jmin (k + 1, n - 1);
            const float f = at - (float) k;
            sung[i] = yOf (runSung[k] + f * (runSung[k1] - runSung[k]));
            tuned[i] = yOf (runTuned[k] + f * (runTuned[k1] - runTuned[k]));
            across[i] = clamp01 ((x - left) / 62.0f) * clamp01 (0.25f + 0.3f * juce::jmin (x - x0, x1 - x));      // out of the dark beside the keyboard; soft ends
        }
    };

    const uint32_t end = reader.end();
    const double oldest = pos - (double) (right - left) * perPixel - 2.0;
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

    // what moves lies between these heights
    juce::Range<float> used;
    ColumnRaster::include (used, sung, across, 3.0f);
    if (on) ColumnRaster::include (used, tuned, across, ColumnRaster::glowRoom (5.5f, 4.1f));
    for (const auto& b : bars) used = used.getUnionWith (juce::Range<float>::withStartAndLength (yOf ((float) b.note) - 6.0f, 17.0f));
    raster.moving (used, left - 2.0f, right + 4.0f);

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
        raster.end();
        return;
    }
    for (size_t i = 0; i < columns; ++i) { high[i] = juce::jmin (sung[i], tuned[i]); low[i] = juce::jmax (sung[i], tuned[i]); }
    raster.body (high, low, purple, 0.3f, 0.0f, 0.3f, 1.0f, across);
    raster.line (sung, 0.9f, purple, 0.8f, across);
    raster.glow (tuned, 5.5f, 4.1f, warm, 0.3f, across);
    raster.line (tuned, 1.8f, lighter (warm, 0.2f), 1.0f, across);
    raster.end();
}

void PitchDisplay::paintKeys (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const float h = rowHeight();
    const auto mask = proc.getScaleMask();
    const int sounding = soundingKey();
    const int first = (int) std::floor (middle - rows * 0.5f) - 2, last = first + (int) rows + 5;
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
        const float column = dark ? r.getRight() - 12.0f : 46.8f;
        g.drawText (noteName (n, pc == 0), juce::Rectangle<float> (40.0f, h).withCentre ({ column, y }), juce::Justification::centred, false);
    }
}

void PitchDisplay::paint (juce::Graphics& g)
{
    paintRaster (g);
    const int sounding = soundingKey();
    keys.paint (g, *this, keyArea(), { { middle, floor, (float) proc.getScaleMask(), proc.getScale() == Scale::chromatic ? 1.0f : 0.0f, (float) hoverNote,
                                         (float) sounding, sounding >= 0 ? juce::jmin (1.0f, presence.current) : 0.0f }, {} }, [this] (juce::Graphics& into) { paintKeys (into); });

    // the note being sung, at the head of its trace
    if (presence.current > 0.02f && tagY > 0.0f)
    {
        const auto& t = st::Theme::get();
        const bool on = isOn (proc, ids::tuneOn) && isOn (proc, ids::correctionOn);
        drawPill (g, tag(), on ? style::leadColour() : t.textDim, 0.0f, presence.current);
        g.setFont (st::fonts::semibold (12.5f));
        g.setColour (t.text.withAlpha (presence.current));
        g.drawText (note, tag(), juce::Justification::centred, false);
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
    lastLevel.inDb = lastLevel.outDb = lowest();
}

void DynamicsDisplay::releasePictures()
{
    for (auto* p : { &grips[0], &grips[1], &numbers, &ribbonBack, &ribbonFront, &offTag }) p->release();
}

bool DynamicsDisplay::isOnNow (const EngineSettings& s) const { return module == Module::gate ? s.gate.on : module == Module::deEsser ? s.ess.on : s.comp.on; }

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
    int line = -1;
    float nearest = 5.0f;
    for (int i = 0; i < (int) all.size() && p.y < floor; ++i) if (const float d = std::abs (p.y - yOf (all[(size_t) i].db)); d < nearest) { nearest = d; line = i; }
    if (line >= 0) return line;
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

void DynamicsDisplay::setLine (float db)
{
    if (module == Module::compressor)
    {
        const auto type = (CompType) choice (proc, ids::compType);
        dragParam->setValueNotifyingHost (dragParam->convertTo0to1 (Compressor::amountForThreshold (type, db) * 100.0f));
        return;
    }
    dragParam->setValueNotifyingHost (dragParam->convertTo0to1 (db <= lowest() + 0.5f ? limits::gateOff : db));
}

juce::Range<float> DynamicsDisplay::bandAfter (int item, juce::Range<float> was, float ratio) const
{
    const auto lows = proc.param (ids::essLow).getNormalisableRange().getRange(), highs = proc.param (ids::essHigh).getNormalisableRange().getRange();
    const float lo = was.getStart(), hi = was.getEnd();
    if (item == 10) return was.withStart (lows.clipValue (juce::jmin (hi * 0.8f, lo * ratio)));
    if (item == 11) return was.withEnd (highs.clipValue (juce::jmax (lo * 1.25f, hi * ratio)));
    // the band keeps its width at the ends of both
    const float both = juce::jlimit (juce::jmax (lows.getStart() / lo, highs.getStart() / hi), juce::jmin (lows.getEnd() / lo, highs.getEnd() / hi), ratio);
    return { lo * both, hi * both };
}

/** A value that was typed, or the default. */
void DynamicsDisplay::setItem (int item, float normalised)
{
    auto& p = *paramFor (item);
    if (item < 10) { setValue (proc, p, normalised); return; }
    const auto was = band(), to = bandAfter (movedBy (item), was, p.convertFrom0to1 (normalised) / (item == 11 ? was.getEnd() : was.getStart()));
    if (movedBy (item) == 12) setParams (proc, "De-Esser Band", { { ids::essLow, to.getStart() }, { ids::essHigh, to.getEnd() } });
    else setValue (proc, p, p.convertTo0to1 (item == 11 ? to.getEnd() : to.getStart()));
}

void DynamicsDisplay::resetItem (int item)
{
    auto def = [this] (const juce::String& id) { auto& p = proc.param (id); return p.convertFrom0to1 (p.getDefaultValue()); };
    if (movedBy (item) == 12) setParams (proc, "De-Esser Band", { { ids::essLow, def (ids::essLow) }, { ids::essHigh, def (ids::essHigh) } });
    else setItem (item, paramFor (item)->getDefaultValue());
}

void DynamicsDisplay::showBandMenu()
{
    juce::PopupMenu m;
    const bool linked = isOn (proc, ids::essLink);
    m.addSectionHeader ("De-Esser Band");
    m.addItem ("Link the edges", true, linked, [this, linked] { setValue (proc, proc.param (ids::essLink), linked ? 0.0f : 1.0f); });
    m.addItem ("Reset band", [this] { resetItem (12); });
    st::showMenu (m, this, {}, true);
}

void DynamicsDisplay::mouseMove (const juce::MouseEvent& e)
{
    if (! wheelTurn.isResting (e)) setHover (hitTestItem (e.position));
}

void DynamicsDisplay::setHover (int h)
{
    if (h != hover)
    {
        hover = h;
        setMouseCursor (h < 0 ? juce::MouseCursor::NormalCursor : h >= 10 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
        const auto how = juce::String (" Drag it or use the wheel (Shift = fine), double-click types it, ") + st::platform::kCmdKey + "-click resets it, right-click for more";
        setTooltip (h == 12 ? juce::String ("Drag to move the band the de-esser listens to, or use the wheel (Shift = fine). Double-click resets it, right-click for more")
                    : h >= 10 ? "Edge of the band the de-esser listens to." + how
                    : h == 1 ? "Close: below this level the gate shuts (after Hold)." + how : h == 0 && module == Module::gate ? "Open: the gate opens above this level." + how
                    : h == 0 ? "Threshold: lower is more compression." + how : juce::String());
        refresh();
    }
}

void DynamicsDisplay::mouseDown (const juce::MouseEvent& e)
{
    const int item = hitTestItem (e.position);
    st::WheelTurn::endAny();
    if (e.getNumberOfClicks() < 3) st::ValueEntry::closeAny();       // what was typed comes before this gesture
    if (item < 0) return;
    if (e.mods.isPopupMenu())
    {
        if (item == 12) showBandMenu(); else st::showParameterMenu (*this, *paramFor (item), [this, item] { resetItem (item); });
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isAltDown()) { resetItem (item); return; }
    dragged = movedBy (item);
    dragParam = paramFor (dragged);
    proc.undoManager.beginNewTransaction (dragged == 12 ? juce::String ("De-Esser Band") : dragParam->getName (48));
    dragParam->beginChangeGesture();
    if (dragged == 12) proc.param (ids::essHigh).beginChangeGesture();
    trail.begin (e);
    if (dragged < 10) from = yOf (lines()[(size_t) dragged].db);
    fromBand = band();
}

void DynamicsDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragParam == nullptr) return;
    const auto way = trail.move (e);
    entry = {};                                                      // left open by the third press of a triple click: the drag counts
    if (dragged < 10) { setLine (dbAt (from + way.y)); refresh(); return; }

    const auto to = bandAfter (dragged, fromBand, std::pow (20.0f, way.x / ribbon().getWidth()));
    auto set = [this] (const juce::String& id, float hz) { auto& p = proc.param (id); p.setValueNotifyingHost (p.convertTo0to1 (hz)); };
    if (dragged != 11) set (ids::essLow, to.getStart());
    if (dragged != 10) set (ids::essHigh, to.getEnd());
    refresh();
}

void DynamicsDisplay::mouseUp (const juce::MouseEvent&)
{
    if (dragParam == nullptr) return;
    letGo();
    dragged = -1;
    refresh();
}

void DynamicsDisplay::letGo()
{
    if (dragParam == nullptr) return;
    if (dragged == 12) proc.param (ids::essHigh).endChangeGesture();
    std::exchange (dragParam, nullptr)->endChangeGesture();
}

void DynamicsDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int item = hitTestItem (e.position);
    if (item < 0 || e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;
    if (item == 12) { resetItem (item); return; }
    auto& p = *paramFor (item);
    const auto area = item < 10 ? pill (item) : juce::Rectangle<float> (72.0f, 20.0f).withCentre ({ ribbonX (p.convertFrom0to1 (p.getValue())), ribbon().getCentreY() });
    typeValue (entry, *this, area.getSmallestIntegerContainer(), p, [this, item] (float v) { setItem (item, v); });
    typed = item;
}

void DynamicsDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheelTurn.goesOn (e) || wheelItem < 0) wheelItem = hitTestItem (e.position);
    const int item = movedBy (wheelItem);
    if (item < 0 || dragParam != nullptr) { juce::Component::mouseWheelMove (e, w); return; }
    const float steps = st::feel::wheelSteps (e, w);
    auto& p = *paramFor (item);
    if (item < 10)
    {
        // the line goes up with the wheel, as with a drag: for the compressor that is less. The gate never closes above its opening
        std::optional<juce::Range<float>> room;
        if (item == 1) room = juce::Range<float> (limits::gateOff, raw (proc, ids::gateOpen));
        wheelTurn.turnBy (p, &proc.undoManager, module == Module::compressor ? -steps : steps, room);
    }
    else
    {
        const auto was = band(), least = bandAfter (item, was, 0.01f), most = bandAfter (item, was, 100.0f);
        const auto room = item == 11 ? juce::Range<float> (least.getEnd(), most.getEnd()) : juce::Range<float> (least.getStart(), most.getStart());
        if (wheelTurn.turnBy (p, &proc.undoManager, steps, room) && item == 12)
        {
            auto& other = proc.param (ids::essHigh);
            other.beginChangeGesture();
            other.setValueNotifyingHost (other.convertTo0to1 (was.getEnd() * raw (proc, ids::essLow) / was.getStart()));
            other.endChangeGesture();
            st::gesture::nameStep (p, &proc.undoManager);             // the same step
            proc.undoManager.setCurrentTransactionName ("De-Esser Band");
        }
    }
    refresh();
}

void DynamicsDisplay::tick (double dt)
{
    const int fresh = reader.update();
    scroll.update (dt, reader.end(), reader.getFrameRate());
    const float now = fresh > 0 ? reader.peakOfNewest (fresh).grDb : 0.0f;
    reduction = now < reduction ? now : reduction + (now - reduction) * (1.0f - std::exp (-8.0f * (float) dt));
    if (reduction > -0.02f) reduction = 0.0f;
    const auto s = proc.readSettings();
    const double pos = scroll.getPosition();
    const bool resting = standsStill (fresh);
    if (changed ({ isOnNow (s) ? 1.0f : 0.0f, s.gate.openDb, s.gate.closeDb, (float) s.comp.type, s.comp.amount, s.ess.lowHz, s.ess.highHz, (float) s.ess.intensity })) refresh();
    else if (! resting && changed ({ (float) std::floor (pos), (float) (pos - std::floor (pos)) }, 1)) repaintMoving();
    if (module == Module::deEsser && changed ({ reduction }, 2)) repaint (ribbon().getSmallestIntegerContainer());
}

bool DynamicsDisplay::standsStill (int fresh)
{
    // silence, or one level from edge to edge, looks the same wherever it has scrolled to
    auto differs = [] (float a, float b) { return std::abs (a - b) > 0.03f; };
    for (int64_t f = (int64_t) reader.end() - juce::jmin (fresh, reader.size()); f < (int64_t) reader.end(); ++f)
    {
        const auto& frame = reader.at ((uint32_t) f);
        auto seen = [this] (float db) { return db <= lowest() + 0.5f ? lowest() : juce::jmin (0.0f, db); };
        const st::LevelHistory::Frame now { seen (frame.inDb), seen (frame.outDb), juce::jmin (0.0f, frame.grDb) };
        if (! differs (now.inDb, lastLevel.inDb) && ! differs (now.outDb, lastLevel.outDb) && ! differs (now.grDb, lastLevel.grDb)) continue;
        lastLevel = now;
        levelSince = f;
    }
    const auto oldest = (int64_t) (scroll.getPosition() - 5.0 * reader.getFrameRate() * 1.05) - 4;
    const bool nothing = lastLevel.inDb <= lowest() && lastLevel.outDb <= lowest() && lastLevel.grDb > -0.03f;
    const bool was = still;
    still = levelSince < oldest && (nothing || (int64_t) reader.begin() < oldest);
    if (reader.size() < 2 || (nothing && levelSince == 0)) still = true;
    return still && was;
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

void DynamicsDisplay::render()
{
    const auto s = proc.readSettings();
    const bool on = isOnNow (s);
    const auto warm = style::leadColour(), purple = style::reductionColour(), grey = st::Theme::get().spectrum;
    const float tall = (float) getHeight(), life = on ? 1.0f : 0.4f;
    const float w = (float) getWidth();
    const auto columns = (size_t) raster.size();
    worked.resize (columns);
    line.resize (columns);
    if (raster.ground ({ tall, floor }))
    {
        raster.backdrop ([tall] (float y) { return screenAt (y / tall); });
        // level scale
        for (size_t i = 0; i < columns; ++i) worked[i] = clamp01 (4.0f * juce::jmin (raster.xAt ((int) i), w - raster.xAt ((int) i)) / w);
        for (float db = 0.0f; db > lowest(); db -= 12.0f)
        {
            std::fill (line.begin(), line.end(), yOf (db));
            raster.line (line, 0.7f, juce::Colours::white, db > -0.5f ? 0.08f : 0.05f, worked);
        }
    }
    const bool any = sample();
    const auto all = lines();

    // what moves: the levels down to the lower edge, what hangs from the top, and the thresholds in front of both
    juce::Range<float> used;
    auto use = [&used] (float from, float to) { used = used.isEmpty() ? juce::Range<float> (from, to) : used.getUnionWith ({ from, to }); };
    if (any)
    {
        ColumnRaster::include (used, out, across, 3.0f);
        if (module != Module::compressor) ColumnRaster::include (used, in, across, 3.0f);
        if (used.getStart() < tall) use (used.getStart(), tall);
        juce::Range<float> taken;
        ColumnRaster::include (taken, gain, gainAcross, ColumnRaster::glowRoom (4.0f, 4.0f));
        if (! taken.isEmpty()) use (0.0f, taken.getEnd());
    }
    for (const auto& l : all) use (yOf (l.db) - 3.0f, yOf (l.db) + 3.0f);
    raster.moving (used.getStart(), juce::jmin (tall, used.getEnd()));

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
    raster.end();
}

void DynamicsDisplay::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float w = (float) getWidth(), right = w - 54.0f;
    const auto s = proc.readSettings();
    paintRaster (g);

    numbers.paint (g, *this, juce::Rectangle<float> (right - 4.0f, 16.0f, 50.0f, floor - 12.0f).getSmallestIntegerContainer(), { { floor }, {} }, [&] (juce::Graphics& into)
    {
        for (float db = 0.0f; db > lowest(); db -= 12.0f)
            drawValue (into, juce::String (juce::roundToInt (db)), "", { right, yOf (db) - 8.0f, 42.0f, 16.0f }, 10.5f, juce::Justification::right, t.textFaint.brighter (0.2f));
    });

    const auto all = lines();
    for (int i = (int) all.size(); --i >= 0;)
    {
        if (typed == i && entry.isOpen()) continue;
        const bool active = hover == i || dragged == i;
        const auto r = pill (i);
        grips[(size_t) i].paint (g, *this, r.expanded (12.0f).getSmallestIntegerContainer(), { { active ? 1.0f : 0.0f, r.getY() }, all[(size_t) i].text },
                                 [&] (juce::Graphics& into) { drawGrip (into, r, all[(size_t) i].text, active); });
    }
    if (module == Module::deEsser) paintRibbon (g, s);

    if (module == Module::gate && ! (s.gate.openDb > limits::gateOff + 0.05f && s.gate.on))
    {
        const juce::Rectangle<float> r (right - 96.0f, 12.0f, 84.0f, 22.0f);
        offTag.paint (g, *this, r.expanded (2.0f).getSmallestIntegerContainer(), {}, [&] (juce::Graphics& into) { drawTag (into, "Gate off", r, t.textDim); });
    }
}

/** De-Esser: the band it listens to, on its own small frequency axis. */
void DynamicsDisplay::paintRibbon (juce::Graphics& g, const EngineSettings& s)
{
    const auto& t = st::Theme::get();
    const auto warm = style::controlColour(), purple = style::reductionColour();
    const auto r = ribbon();
    const float lo = ribbonX (s.ess.lowHz), hi = ribbonX (juce::jmax (s.ess.highHz, s.ess.lowHz * 1.05f));
    const juce::Rectangle<float> band (lo, r.getY(), hi - lo, r.getHeight());
    const auto area = r.expanded (14.0f, 10.0f).getSmallestIntegerContainer();
    const StillPicture::Key key { { lo, hi, (float) hover, floor }, {} };
    ribbonBack.paint (g, *this, area, key, [&] (juce::Graphics& into)
    {
        into.setColour (juce::Colour (0xff0e0d10).withAlpha (0.86f));
        into.fillRoundedRectangle (r, 7.6f);
        into.setColour (warm.withAlpha (hover == 12 ? 0.2f : 0.14f));
        into.fillRect (band);
        into.setColour (warm.withAlpha (0.13f));
        for (float f : { 0.25f, 0.5f, 0.75f }) into.fillRect (band.withY (r.getY() + r.getHeight() * f - 0.35f).withHeight (0.7f));
    });
    if (const float depth = clamp01 (-reduction / juce::jmax (1.0f, DeEsser::maxReductionDb (s.ess.intensity))); depth > 0.0f)
    {
        g.setColour (purple.withAlpha (juce::jmin (0.65f, 0.95f * std::sqrt (depth))));
        g.fillRect (band);
    }
    ribbonFront.paint (g, *this, area, key, [&] (juce::Graphics& into)
    {
        into.setColour (warm);
        into.fillRect (band.withTop (r.getBottom() - 1.6f));
        into.setColour (juce::Colours::white.withAlpha (0.1f));
        into.drawRoundedRectangle (r.reduced (0.35f), 7.25f, 0.7f);
        into.setFont (st::fonts::medium (10.5f));
        for (float hz : { 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
        {
            const float x = ribbonX (hz);
            if (std::abs (x - lo) < 15.0f || std::abs (x - hi) < 15.0f) continue;
            into.setColour (hz > s.ess.lowHz && hz < s.ess.highHz ? t.text.withAlpha (0.9f) : t.textFaint);
            into.drawText (juce::String (juce::roundToInt (hz / 1000.0f)) + "k", juce::Rectangle<float> (36.0f, r.getHeight()).withCentre ({ juce::jlimit (r.getX() + 14.0f, r.getRight() - 16.0f, x), r.getCentreY() }),
                           juce::Justification::centred, false);
        }
        drawHandle (into, { lo, r.getCentreY() }, hover == 10 || hover == 12);
        drawHandle (into, { hi, r.getCentreY() }, hover == 11 || hover == 12);
    });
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

SpectrumDisplay::~SpectrumDisplay()
{
    stopListening();
    letGo();
}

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

void SpectrumDisplay::releasePictures()
{
    for (auto* p : { &hertz, &decibels, &legend, &hint, &boxBack, &boxFront, &cutHandle, &cutTag }) p->release();
    for (auto& p : bandPictures) p.release();
}

bool SpectrumDisplay::isOnNow (const EngineSettings& s) const { return module == Module::shape ? s.shape.on : module == Module::eq ? s.eq.on : s.sat.on; }

void SpectrumDisplay::resized()
{
    // the analysers need not tell of anything below the lower edge
    const float bottom = -96.0f + 88.0f * 34.0f / juce::jmax (1.0f, (float) getHeight() + 30.0f);
    before.setLowestShownDb (bottom);
    after.setLowestShownDb (bottom);
}

void SpectrumDisplay::shown (bool visible)
{
    Display::shown (visible);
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
    // all: something changed that the whole picture depends on; moves: what moves with the music
    bool moves = after.update (dt), all = false;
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
        all = changed ({ s.on ? 1.0f : 0.0f, s.amount, s.tiltDb, (float) s.target, shape.hasMeasured() ? 1.0f : 0.0f, shape.isAnalysing() ? 1.0f : 0.0f,
                         std::accumulate (voice.begin(), voice.end(), 0.0f), voice[4], voice[15] });
        if (shape.isAnalysing()) repaint (progressBar().expanded (16.0f).getSmallestIntegerContainer());
    }
    if (module == Module::eq)
    {
        const auto eq = proc.readSettings().eq;
        // the bands as one number: equal settings give equal sums
        double sum = 0.0;
        int at = 1;
        for (const auto& b : eq.bands) for (double v : { b.on ? 1.0 : 0.0, (double) b.freq, (double) b.gainDb, (double) b.q, (double) b.slope }) sum += v * std::sqrt ((double) ++at);
        if (changed ({ eq.on ? 1.0f : 0.0f, eq.scale, (float) sum, (float) (sum - (double) (float) sum), gainRange.current, (float) selected, (float) hover })) { curveStale = true; all = true; }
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
        live = peak > live ? peak : live + (peak - live) * (1.0f - std::exp (-9.0f * (float) dt));
        if (live < 0.001f) live = 0.0f;
        const auto s = proc.readSettings().sat;
        all = changed ({ s.on ? 1.0f : 0.0f, s.mix, s.drive, s.lowCut, (float) s.type });
        if (changed ({ live > seenFrom ? live : 0.0f }, 1)) repaint (box().getSmallestIntegerContainer());
    }
    if (all) refresh(); else if (moves) repaintMoving();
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
    if (module != Module::saturation) raster.line (behind, 0.7f, grey, on ? 0.22f : 0.12f, across);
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

void SpectrumDisplay::render()
{
    const auto s = proc.readSettings();
    const bool on = isOnNow (s), gains = module != Module::saturation;
    const float tall = (float) getHeight(), w = (float) getWidth();
    const auto columns = (size_t) raster.size();
    if (raster.ground ({ tall, floor, gains ? gainRange.current : 0.0f }))
    {
        raster.backdrop ([tall] (float y) { return screenAt (y / tall); });
        for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 }) raster.upright (xOf (hz), 22.0f, tall, 0.05f);
        if (gains)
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
    }

    // what moves: the spectrum down to the lower edge, and the curves in front of it
    across.assign (columns, 1.0f);
    juce::Range<float> used;
    readSpectrum (after, level);
    ColumnRaster::include (used, level, across, 3.0f);
    if (gains)
    {
        readSpectrum (before, behind);
        ColumnRaster::include (used, behind, across, 3.0f);
    }
    bool own = false;
    if (module == Module::eq)
    {
        own = prepareEq (s);
        if (own) ColumnRaster::include (used, other, across, 3.0f);
    }
    else if (module == Module::shape)
    {
        prepareShape (s);
        for (const auto* y : { &voiceY, &targetY }) if (! y->empty()) ColumnRaster::include (used, *y, across, 3.0f);
        if (busiest > 0.1f) ColumnRaster::include (used, other, across, 3.0f);
    }
    if (gains)
    {
        ColumnRaster::include (used, curveY, across, ColumnRaster::glowRoom (4.5f, 4.0f));
        const float middle = yOfGain (0.0f);
        used = used.getUnionWith ({ middle - 2.0f, middle + 2.0f });
    }
    const bool cutOff = ! gains && hasLowCut (s);
    raster.moving (cutOff ? 0.0f : juce::jmin (used.getStart(), tall), tall);

    renderSpectrum (s, on);
    if (module == Module::shape) renderShape (on);
    else if (module == Module::eq) renderEq (on, own);
    else if (cutOff)
    {
        // what stays clean lies back in the dark
        const float x = xOf (s.sat.lowCut);
        level.assign (columns, -4.0f);
        zero.assign (columns, tall + 4.0f);
        for (size_t i = 0; i < columns; ++i) { const float at = raster.xAt ((int) i); across[i] = at < x ? 0.5f - 0.28f * at / x : 0.0f; }
        raster.body (level, zero, st::Theme::get().bg0, 1.0f, 0.0f, 1.0f, tall, across);
    }
    raster.end();
}

bool SpectrumDisplay::prepareEq (const EngineSettings& s)
{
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
    return own && other.size() == columns;
}

void SpectrumDisplay::renderEq (bool on, bool own)
{
    const auto c = style::moduleColour (Module::eq);
    if (own)
    {
        // what the band in hand does on its own
        const auto columns = (size_t) raster.size();
        const float middle = yOfGain (0.0f);
        level.resize (columns);
        threads.resize (columns);
        for (size_t i = 0; i < columns; ++i) { level[i] = juce::jmin (other[i], middle); threads[i] = juce::jmax (other[i], middle); }
        raster.body (level, threads, c, 0.12f, 0.0f, 0.12f, 1.0f, across);
        raster.line (other, 0.7f, c, 0.35f, across);
    }
    renderCurve (curveY, c, on ? 1.0f : 0.4f);
}

/** The curves of Shape. Only what Dynamics does moves; the others are worked out when something they depend on changes. */
void SpectrumDisplay::prepareShape (const EngineSettings& settings)
{
    auto& shape = proc.getEngine().shape;
    const auto& s = settings.shape;
    const float w = (float) getWidth();
    const bool known = shape.hasMeasured();
    const auto voice = shape.measured();
    const auto columns = (size_t) raster.size();
    const auto eqCurve = Shape::correction (voice, known, s);

    std::vector<float> now (voice.begin(), voice.end());
    now.insert (now.end(), eqCurve.begin(), eqCurve.end());
    for (float v : { known ? 1.0f : 0.0f, (float) s.target, gainRange.current, floor, w, raster.pixel(), raster.xAt (0), (float) columns }) now.push_back (v);
    if (now != curvesOf)
    {
        curvesOf = std::move (now);
        // the voice as it was measured and where it should go (levels relative to each other, +-15 dB around their mean)
        const auto target = known ? ShapeTargets::fitted (s.target, voice) : ShapeTargets::curve (s.target);
        float mean = 0.0f;
        for (int b = 3; b < 20; ++b) mean += target[(size_t) b] / 17.0f;
        auto levels = [&] (const ShapeCurve& c, Columns& y)
        {
            curve ([&] (double hz) { return (Shape::curveAt (c, juce::jlimit (70.0, 17500.0, hz)) - mean) * 0.62f - 1.0f; }, y);
        };
        voiceY.clear();
        if (known) levels (voice, voiceY);
        levels (target, targetY);
        curve ([&] (double hz) { return Shape::curveAt (eqCurve, hz); }, curveY);
        sides.resize (columns);
        dots.resize (columns);
        for (size_t i = 0; i < columns; ++i)
        {
            const float x = raster.xAt ((int) i);
            sides[i] = clamp01 ((juce::jmin (x, w - x) - 20.0f) / (0.2f * w));
            dots[i] = sides[i] * clamp01 ((2.6f - std::abs (std::fmod (x, 10.0f) - 5.0f)) / raster.pixel() + 0.5f);
        }
    }

    busiest = 0.0f;
    for (float v : dyn) busiest = juce::jmax (busiest, std::abs (v));
    if (busiest <= 0.1f) return;
    curve ([&] (double hz)
    {
        const double pos = juce::jlimit (0.0, (double) (Shape::kDynBands - 1), (Shape::kDynBands - 1) * std::log (hz / 60.0) / std::log (300.0));
        const int i = juce::jmin ((int) pos, Shape::kDynBands - 2);
        const float f = (float) (pos - i);
        return Shape::curveAt (eqCurve, hz) + dyn[(size_t) i] + f * (dyn[(size_t) i + 1] - dyn[(size_t) i]);
    }, other);
}

void SpectrumDisplay::renderShape (bool on)
{
    const auto& t = st::Theme::get();
    const auto columns = (size_t) raster.size();
    if (! voiceY.empty()) raster.line (voiceY, 1.3f, t.spectrum, 0.6f, sides);
    raster.line (targetY, 1.3f, t.accent, 0.75f, dots);

    // the correction, with what Dynamics does on top right now
    const auto purple = style::moduleColour (Module::shape);
    if (busiest > 0.1f)
    {
        level.resize (columns);
        threads.resize (columns);
        zero.resize (columns);
        for (size_t i = 0; i < columns; ++i)
        {
            level[i] = juce::jmin (other[i], curveY[i]);
            threads[i] = juce::jmax (other[i], curveY[i]);
            zero[i] = clamp01 (0.5f * (threads[i] - level[i]));
        }
        raster.body (level, threads, purple, 0.42f, 0.0f, 0.42f, 1.0f, zero);
        raster.line (other, 0.9f, lighter (purple, 0.35f), 0.85f, zero);
    }
    renderCurve (curveY, purple, on ? 1.2f : 0.4f);
}

//==============================================================================
/** The numbers of the two axes. */
void SpectrumDisplay::paintGrid (juce::Graphics& g, bool gains)
{
    const auto& t = st::Theme::get();
    hertz.paint (g, *this, { 0, 5, getWidth(), 18 }, { { floor }, {} }, [&] (juce::Graphics& into)
    {
        into.setFont (st::fonts::medium (10.5f));
        into.setColour (t.textFaint);
        for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
            into.drawText (hz >= 1000.0 ? juce::String (juce::roundToInt (hz / 1000.0)) + "k" : juce::String (juce::roundToInt (hz)),
                           juce::Rectangle<float> (40.0f, 12.0f).withCentre ({ xOf (hz), 14.0f }), juce::Justification::centred, false);
    });
    if (! gains) return;
    decibels.paint (g, *this, juce::Rectangle<float> (plot().getRight() - 46.0f, plot().getY() - 10.0f, 40.0f, plot().getHeight() + 20.0f).getSmallestIntegerContainer(), { { floor, gainRange.current }, {} }, [&] (juce::Graphics& into)
    {
        const float step = gainRange.current > 18.0f ? 12.0f : 6.0f;
        for (float db = -24.0f; db <= 24.0f; db += step)
            if (std::abs (db) <= gainRange.current - 1.0f)
                drawValue (into, (db > 0.0f ? "+" : "") + juce::String (juce::roundToInt (db)), "", { plot().getRight() - 42.0f, yOfGain (db) - 8.0f, 32.0f, 16.0f }, 10.5f, juce::Justification::right, t.textFaint);
    });
}

void SpectrumDisplay::paint (juce::Graphics& g)
{
    paintRaster (g);
    paintGrid (g, module != Module::saturation);
    if (module == Module::shape) paintShape (g);
    else if (module == Module::eq) paintEq (g);
    else paintSaturation (g);
}

//==============================================================================
void SpectrumDisplay::paintShape (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto purple = style::moduleColour (Module::shape);
    const auto& shape = proc.getEngine().shape;
    const bool known = shape.hasMeasured(), busy = shape.isAnalysing();
    if (known && ! busy)
    {
        legend.paint (g, *this, juce::Rectangle<float> (18.0f, floor - 32.0f, 420.0f, 20.0f).getSmallestIntegerContainer(), { { floor }, {} }, [&] (juce::Graphics& into)
        {
            float x = 24.0f;
            const float y = floor - 22.0f;
            struct Entry { const char* name; juce::Colour colour; bool dashed; };
            for (const auto& e : { Entry { "Your voice", t.spectrum, false }, Entry { "Target", t.accent, true }, Entry { "Correction", lighter (purple, 0.15f), false } })
            {
                into.setColour (e.colour.withAlpha (0.9f));
                if (e.dashed) for (float d : { 0.0f, 7.0f }) into.fillRoundedRectangle (x + d, y - 0.8f, 5.0f, 1.6f, 0.8f);
                else into.fillRoundedRectangle (x, y - 0.8f, 12.0f, 1.6f, 0.8f);
                into.setColour (t.textDim);
                into.setFont (st::fonts::medium (11.0f));
                into.drawText (e.name, juce::Rectangle<float> (x + 18.0f, y - 8.0f, 80.0f, 16.0f), juce::Justification::centredLeft, false);
                x += 30.0f + st::fonts::stringWidth (st::fonts::medium (11.0f), e.name) + 8.0f;
            }
        });
        return;
    }

    const juce::Rectangle<float> middle (0.0f, 40.0f, (float) getWidth(), floor - 80.0f);
    const float progress = shape.progress();
    const int says = ! busy ? 0 : progress < 0.02f ? 1 : 2;
    static const char* const titles[] = { "Let Shape hear the voice", "Sing or play your vocal", "Listening to your voice" };
    hint.paint (g, *this, middle.withSizeKeepingCentre (664.0f, 242.0f).getSmallestIntegerContainer(), { { (float) says, floor }, {} }, [&] (juce::Graphics& into)
    {
        drawHint (into, titles[says], busy ? "About ten seconds of singing is enough; pauses don't count" : "Press Analyze and play the vocal: Shape works out the EQ that brings it to the target", middle);
    });
    if (! busy) return;
    const auto bar = progressBar();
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

/** A band's ring point with its number; the selected one is filled. */
void SpectrumDisplay::paintBand (juce::Graphics& g, const EngineSettings& s, int b, bool crossed) const
{
    const auto& t = st::Theme::get();
    const auto warm = style::moduleColour (Module::eq);
    const bool sel = b == selected, over = b == hover || b == dragged, on = s.eq.bands[(size_t) b].on;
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
    g.drawText (juce::String (b + 1), juce::Rectangle<float> (16.0f, 12.0f).withCentre ({ c.x, c.y + (crossed ? r + 9.0f : -r - 9.0f) }), juce::Justification::centred, false);
}

void SpectrumDisplay::paintEq (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto s = proc.readSettings();
    for (int pass = 0; pass < 2; ++pass)
        for (int b = 0; b < eqband::count; ++b)
        {
            const bool sel = b == selected, over = b == hover || b == dragged;
            if ((pass == 1) != (sel || over)) continue;
            const auto c = handle (b, s);
            const auto column = (size_t) juce::jmax (0, (int) (c.x / raster.pixel()));
            const float above = c.y - 3.6f - (over ? 0.8f : 0.0f) - 9.0f;
            const bool crossed = ! sel && column < curveY.size() && std::abs (curveY[column] - above) < 8.0f;
            bandPictures[(size_t) b].paint (g, *this, juce::Rectangle<float> (24.0f, 46.0f).withCentre (c).getSmallestIntegerContainer(),
                                            { { c.x, c.y, sel ? 1.0f : 0.0f, over ? 1.0f : 0.0f, s.eq.bands[(size_t) b].on ? 1.0f : 0.0f, crossed ? 1.0f : 0.0f }, {} },
                                            [&] (juce::Graphics& into) { paintBand (into, s, b, crossed); });
        }

    // what the selected (or hovered) band does, and its listen button
    const int shownBand = hover >= 0 && hover < eqband::count ? hover : selected;
    if ((hover >= 0 || dragged >= 0) && ! entry.isOpen())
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
void SpectrumDisplay::paintSaturation (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto warm = style::controlColour(), purple = style::moduleColour (Module::saturation);
    const auto settings = proc.readSettings();
    const auto& s = settings.sat;

    // below the low cut the voice stays clean
    if (hasLowCut (settings))
    {
        const float x = xOf (s.lowCut);
        const bool active = hover == 0 || dragged == 0;
        st::paint::fadedLine (g, { x, 22.0f }, { x, (float) getHeight() }, warm.withAlpha (active ? 1.0f : 0.7f), 1.2f, 0.2f);
        cutHandle.paint (g, *this, juce::Rectangle<float> (24.0f, 32.0f).withCentre ({ x, floor * 0.5f }).getSmallestIntegerContainer(), { { x, active ? 1.0f : 0.0f }, {} },
                         [&] (juce::Graphics& into) { drawHandle (into, { x, floor * 0.5f }, active); });
        const auto text = s.lowCut <= 20.5f ? juce::String ("Low Cut") : "Clean below " + st::params::formatHz (s.lowCut);
        const auto r = cutTagArea (settings);
        cutTag.paint (g, *this, r.expanded (2.0f).getSmallestIntegerContainer(), { { r.getX() }, text }, [&] (juce::Graphics& into) { drawTag (into, text, r, t.textDim, 11.2f); });
    }

    // the transfer curve: in from the left, out upward, with the voice riding on it
    const auto frame = box();
    const auto in = frame.reduced (18.0f);
    auto at = [&] (float x)
    {
        const float wet = Saturation::shape (s.type, s.drive, x);
        const float y = x + s.mix * (wet - x);
        return juce::Point<float> (in.getCentreX() + 0.5f * in.getWidth() * x, in.getCentreY() - 0.5f * in.getHeight() * juce::jlimit (-1.0f, 1.0f, y));
    };
    const StillPicture::Key key { { s.on ? 1.0f : 0.0f, s.mix, s.drive, (float) s.type, frame.getX(), frame.getWidth() }, {} };
    boxBack.paint (g, *this, frame.expanded (13.0f).getSmallestIntegerContainer(), key, [&] (juce::Graphics& into)
    {
        into.setColour (juce::Colour (0xff151418).withAlpha (0.75f));
        into.fillRoundedRectangle (frame, 13.8f);
        style::paintCard (into, frame, 13.8f, warm, 0.0f);
        st::paint::fadedLine (into, { in.getX(), in.getCentreY() }, { in.getRight(), in.getCentreY() }, juce::Colours::white.withAlpha (0.12f), 0.8f, 0.3f);
        st::paint::fadedLine (into, { in.getCentreX(), in.getY() }, { in.getCentreX(), in.getBottom() }, juce::Colours::white.withAlpha (0.12f), 0.8f, 0.3f);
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
        into.setColour (purple.withAlpha (0.2f * life));                 // how far the curve bends away from the straight line
        into.fillPath (bend);
        for (int i = 0; i < 40; ++i)
        {
            const float f = -1.0f + (float) i * 0.05f;
            into.setColour (warm.withAlpha (0.3f));
            into.drawLine ({ straight (f + 0.013f), straight (f + 0.037f) }, 0.9f);
        }
        const juce::PathStrokeType fine (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        into.setColour (lighter (warm, 0.15f).withAlpha (life));
        into.strokePath (shaped, fine);
    });
    const float now = juce::jlimit (0.0f, 1.0f, live);
    if (now > seenFrom)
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
    const juce::Point<float> inAt (in.getRight() - 6.0f, in.getCentreY() + 10.0f), outAt (in.getCentreX() + 17.0f, in.getY() + 5.0f);
    boxFront.paint (g, *this, juce::Rectangle<float> (outAt, inAt).expanded (16.0f, 10.0f).getSmallestIntegerContainer(), { { frame.getX(), frame.getWidth() }, {} }, [&] (juce::Graphics& into)
    {
        into.setFont (st::fonts::medium (10.5f));
        into.setColour (t.textFaint);
        into.drawText ("In", juce::Rectangle<float> (24.0f, 12.0f).withCentre (inAt), juce::Justification::centred, false);
        into.drawText ("Out", juce::Rectangle<float> (28.0f, 12.0f).withCentre (outAt), juce::Justification::centred, false);
    });
}

//==============================================================================
juce::Rectangle<float> SpectrumDisplay::cutTagArea (const EngineSettings& s) const
{
    return juce::Rectangle<float> (138.0f, 20.0f).withPosition (juce::jlimit (8.0f, (float) getWidth() - 146.0f, xOf (s.sat.lowCut) + 10.0f), floor - 40.0f);
}

int SpectrumDisplay::itemAt (juce::Point<float> p) const
{
    if (module == Module::saturation) return p.y < floor && std::abs (p.x - xOf (raw (proc, ids::satLowCut))) < 7.0f ? 0 : -1;
    if (module != Module::eq || p.y >= floor + 20.0f) return -1;
    if (const int b = bandAt (p); b >= 0) return b;
    return (hover == selected || hover == 100) && listenButton (proc.readSettings()).expanded (6.0f).contains (p) ? 100 : -1;
}

void SpectrumDisplay::mouseMove (const juce::MouseEvent& e)
{
    if (! wheelTurn.isResting (e)) setHover (itemAt (e.position));
}

void SpectrumDisplay::setHover (int now)
{
    if (now == hover) return;
    hover = now;
    setMouseCursor (now < 0 ? juce::MouseCursor::NormalCursor : module == Module::saturation ? juce::MouseCursor::LeftRightResizeCursor
                    : now == 100 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
    const juce::String cmd (st::platform::kCmdKey), alt (st::platform::kAltKey);
    setTooltip (now < 0 ? juce::String() : now == 100 ? juce::String ("Hold to hear only this band's range")
                : module == Module::saturation ? "Low Cut: below this the voice stays clean. Drag it or use the wheel (Shift = fine), double-click types it, " + cmd + "-click resets it, right-click for more"
                : eqband::name (now) + ": drag to change (Shift = fine), "
                  + (eqband::isCut (now) ? "wheel for the slope, double-click types the frequency, " + cmd + "-click resets it, "
                                         : "wheel for Q, with " + cmd + " the gain, double-click types a value, " + cmd + "-click resets the gain, Shift-" + cmd + "-click inverts it, ")
                  + alt + "-click switches the band on or off, right-click for more");
    refresh();
}

void SpectrumDisplay::mouseDown (const juce::MouseEvent& e)
{
    st::WheelTurn::endAny();
    if (e.getNumberOfClicks() < 3) st::ValueEntry::closeAny();       // what was typed comes before this gesture
    if (module == Module::saturation)
    {
        if (itemAt (e.position) != 0) return;
        if (e.mods.isPopupMenu()) { st::showParameterMenu (*this, proc.param (ids::satLowCut), [this] { resetCut(); }); return; }
        if (e.mods.isCommandDown() || e.mods.isAltDown()) { resetCut(); return; }
        dragged = 0;
        freqEdit = std::make_unique<juce::ParameterAttachment> (proc.param (ids::satLowCut), [] (float) {}, &proc.undoManager);
        freqEdit->beginGesture();
        from = { xOf (raw (proc, ids::satLowCut)), 0.0f };
        trail.begin (e);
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
    if (e.mods.isShiftDown() && e.mods.isCommandDown()) { invertGain (b); return; }
    if (e.mods.isCommandDown())
    {
        // back to nothing; a cut, which has no gain, goes back to its place
        auto& p = proc.param (ids::eq (b, eqband::isCut (b) ? "freq" : "gain"));
        setValue (proc, p, eqband::isCut (b) ? p.getDefaultValue() : p.convertTo0to1 (0.0f));
        return;
    }
    dragged = b;
    moved = false;
    pendingToggle = e.mods.isAltDown();
    along = Along::both;
    from = handle (b, proc.readSettings());
    fromGain = raw (proc, ids::eq (b, "gain"));
    trail.begin (e);
}

void SpectrumDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged < 0) return;
    auto p = from + trail.move (e);
    if (module == Module::saturation) { entry = {}; freqEdit->setValueAsPartOfGesture ((float) hzAt (p.x)); return; }
    const int far = e.getDistanceFromDragStart();
    if (! moved)
    {
        if (far < (pendingToggle ? 4 : 2)) return;
        moved = true;
        pendingToggle = false;
        entry = {};                                                  // (as in DynamicsDisplay)
        freqEdit = std::make_unique<juce::ParameterAttachment> (proc.param (ids::eq (dragged, "freq")), [] (float) {}, &proc.undoManager);
        freqEdit->beginGesture();
        if (! eqband::isCut (dragged))
        {
            gainEdit = std::make_unique<juce::ParameterAttachment> (proc.param (ids::eq (dragged, "gain")), [] (float) {}, &proc.undoManager);
            gainEdit->beginGesture();
        }
        if (! isOn (proc, ids::eq (dragged, "on")))      // moving a band that is off switches it on
        {
            auto& on = proc.param (ids::eq (dragged, "on"));
            on.beginChangeGesture();
            on.setValueNotifyingHost (1.0f);
            on.endChangeGesture();
        }
    }
    // Alt: along one axis only, the one you started on
    if (! e.mods.isAltDown()) along = Along::both;
    else if (along == Along::both && far > 3) along = std::abs (e.getDistanceFromDragStartX()) >= std::abs (e.getDistanceFromDragStartY()) ? Along::x : Along::y;
    if (along == Along::x) p.y = from.y;
    if (along == Along::y) p.x = from.x;
    freqEdit->setValueAsPartOfGesture (juce::jlimit (20.0f, 20000.0f, (float) hzAt (p.x)));
    if (gainEdit != nullptr)
    {
        // from where the gain is: beyond the range of the display its point stands at the edge
        const float scale = juce::jmax (0.05f, raw (proc, ids::eqScale) * 0.01f), was = fromGain * scale, most = juce::jmax (gainRange.current, std::abs (was));
        gainEdit->setValueAsPartOfGesture (juce::jlimit (-24.0f, 24.0f, juce::jlimit (-most, most, was + gainAt (p.y) - gainAt (from.y)) / scale));
    }
}

void SpectrumDisplay::mouseUp (const juce::MouseEvent& e)
{
    stopListening();
    letGo();
    if (dragged >= 0 && module == Module::eq && moved) proc.undoManager.setCurrentTransactionName ("EQ " + eqband::name (dragged));
    if (std::exchange (pendingToggle, false)) setParams (proc, "EQ " + eqband::name (dragged), { { ids::eq (dragged, "on"), isOn (proc, ids::eq (dragged, "on")) ? 0.0f : 1.0f } });
    dragged = -1;
    mouseMove (e);
    refresh();
}

void SpectrumDisplay::letGo()
{
    for (auto* edit : { &freqEdit, &gainEdit })
        if (const auto a = std::move (*edit)) a->endGesture();
}

void SpectrumDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;       // two quick clicks that switch, reset or invert
    const int item = itemAt (e.position);
    if (module == Module::eq && item >= 0 && item < eqband::count) typeBand (item);
    if (module != Module::saturation || item != 0) return;
    auto& p = proc.param (ids::satLowCut);
    typeValue (entry, *this, cutTagArea (proc.readSettings()).toNearestInt(), p, [this, &p] (float v) { setValue (proc, p, v); });
}

void SpectrumDisplay::typeBand (int b, int field)
{
    static constexpr const char* suffixes[] = { "freq", "gain", "q" };
    selectBand (b);
    if (eqband::isCut (b)) field = 0;
    auto& p = proc.param (ids::eq (b, suffixes[field]));
    const auto at = handle (b, proc.readSettings());
    const auto area = juce::Rectangle<int> (92, 22).withCentre ({ juce::jlimit (54, getWidth() - 54, juce::roundToInt (at.x)), juce::roundToInt (at.y < 58.0f ? at.y + 52.0f : at.y - 34.0f) });
    typeValue (entry, *this, area, p, [this, &p] (float v) { setValue (proc, p, v); }, field == 2 ? "Q " : "").addKeyListener (this);
    entryBand = b;
    entryField = field;
}

/** Tab in the field of a point. */
bool SpectrumDisplay::keyPressed (const juce::KeyPress& key, juce::Component*)
{
    if (! key.isKeyCode (juce::KeyPress::tabKey)) return false;
    // (a message later: the field can't go while it handles a key; what was typed moves the point first)
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SpectrumDisplay> (this)]
    {
        if (safe == nullptr || ! safe->entry.isOpen()) return;
        st::ValueEntry::closeAny();
        safe->typeBand (safe->entryBand, (safe->entryField + 1) % 3);
    });
    return true;
}

void SpectrumDisplay::resetCut() { auto& p = proc.param (ids::satLowCut); setValue (proc, p, p.getDefaultValue()); }

void SpectrumDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheelTurn.goesOn (e) || wheelItem < 0) wheelItem = itemAt (e.position);
    if (wheelItem < 0 || wheelItem == 100 || dragged >= 0) { juce::Component::mouseWheelMove (e, w); return; }
    if (w.isInertial) return;
    if (module == Module::eq) selectBand (wheelItem);
    // over a point: Q, with Cmd the gain; of a cut the slope
    wheelTurn.turn (proc.param (module == Module::saturation ? ids::satLowCut : ids::eq (wheelItem, eqband::isCut (wheelItem) ? "slope" : e.mods.isCommandDown() ? "gain" : "q")), &proc.undoManager, e, w);
}

void SpectrumDisplay::invertGain (int b)
{
    if (const float gain = raw (proc, ids::eq (b, "gain")); ! eqband::isCut (b) && std::abs (gain) > 0.001f)
        setParams (proc, "EQ " + eqband::name (b) + " inverted", { { ids::eq (b, "gain"), -gain } });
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
        m.addItem (4, "Enter value...");
        if (! eqband::isCut (b)) m.addItem (3, "Invert gain");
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
        else if (id == 3) safe->invertGain (b);
        else if (id == 4) safe->typeBand (b);
        else if (id >= 10) setParams (p, name + " Slope", { { ids::eq (b, "slope"), (float) (id - 10) } });
        else setParams (p, name + " reset", { { ids::eq (b, "on"), def (ids::eq (b, "on")) }, { ids::eq (b, "freq"), def (ids::eq (b, "freq")) },
                                              { ids::eq (b, "gain"), 0.0f }, { ids::eq (b, "q"), def (ids::eq (b, "q")) } });
    }, true);
}

} // namespace stvox
