#include "Displays.h"

namespace stvox
{

using style::Module;

namespace
{
    using style::reductionColour;

    /** Text in a soft dark pill. */
    void drawTag (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Colour colour, float height = 11.5f)
    {
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (colour);
        g.setFont (st::fonts::semibold (height));
        g.drawText (text, r, juce::Justification::centred, false);
    }

    /** The hardware-like grip that carries a threshold value. */
    void drawGrip (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, juce::Colour accent, bool active)
    {
        st::paint::softShadow (g, r, r.getHeight() * 0.5f, 8.0f, 0.4f);
        const auto& t = st::Theme::get();
        g.setGradientFill (juce::ColourGradient (t.buttonTop.brighter (active ? 0.22f : 0.06f), 0.0f, r.getY(), t.buttonBottom.brighter (active ? 0.12f : 0.0f), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (accent.withAlpha (active ? 0.95f : 0.65f));
        g.fillEllipse (r.getX() + 9.0f, r.getCentreY() - 2.5f, 5.0f, 5.0f);
        g.setColour (t.text);
        g.setFont (st::fonts::semibold (12.0f));
        g.drawText (text, r.withTrimmedLeft (12.0f), juce::Justification::centred, false);
    }

    void drawHint (juce::Graphics& g, const juce::String& title, const juce::String& text, juce::Rectangle<float> r)
    {
        const auto& t = st::Theme::get();
        const auto c = r.getCentre();
        juce::ColourGradient shade (t.bg0.withAlpha (0.96f), c.x, c.y, t.bg0.withAlpha (0.0f), c.x + 330.0f, c.y, true);
        shade.addColour (0.62, t.bg0.withAlpha (0.9f));
        g.setGradientFill (shade);
        g.saveState();
        g.addTransform (juce::AffineTransform::scale (1.0f, 0.36f, c.x, c.y));
        g.fillEllipse (c.x - 330.0f, c.y - 330.0f, 660.0f, 660.0f);
        g.restoreState();
        g.setColour (t.text);
        g.setFont (st::fonts::semibold (17.0f));
        g.drawText (title, r.withSizeKeepingCentre (r.getWidth(), 24.0f).translated (0.0f, -13.0f), juce::Justification::centred, false);
        g.setColour (t.textDim);
        g.setFont (st::fonts::regular (13.0f));
        g.drawText (text, r.withSizeKeepingCentre (r.getWidth(), 20.0f).translated (0.0f, 12.0f), juce::Justification::centred, false);
    }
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
    repaint();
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
    repaint();
}

void PitchDisplay::mouseDown (const juce::MouseEvent& e)
{
    if (const int n = noteAt (e.position); n >= 0) toggleScaleNote (proc, n);
}

void PitchDisplay::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto accent = style::moduleColour (Module::tune);
    const float w = (float) getWidth(), h = rowHeight();
    const auto mask = proc.getScaleMask();
    const int root = choice (proc, ids::root);
    const bool on = isOn (proc, ids::tuneOn) && isOn (proc, ids::correctionOn);
    const int first = (int) std::floor (centre.current - rows * 0.5f) - 4, last = first + (int) rows + 9;

    // everything fades out below the graph, behind the tiles
    auto rowAlpha = [&] (float y) { return juce::jlimit (0.0f, 1.0f, (floor + 8.0f - y) / 26.0f) * juce::jlimit (0.0f, 1.0f, (y + 6.0f) / 30.0f); };

    // rows of the scale
    for (int n = first; n <= last; ++n)
    {
        const float y = yOf ((float) n), a = rowAlpha (y);
        if (a <= 0.0f || ! stvox::contains (mask, n)) continue;
        const bool isRoot = proc.getScale() != Scale::chromatic && proc.getScale() != Scale::custom && ((n - root) % 12 + 12) % 12 == 0;
        g.setColour (juce::Colours::white.withAlpha ((isRoot ? 0.045f : 0.02f) * a));
        g.fillRect (keyWidth, y - h * 0.5f + 0.5f, w - keyWidth, h - 1.0f);
        st::paint::fadedLine (g, { keyWidth, y }, { w, y }, juce::Colours::white.withAlpha ((isRoot ? 0.11f : 0.05f) * a), 1.0f, 0.25f);
    }

    // traces
    const double pos = scroll.getPosition();
    const float right = w - tagWidth, left = keyWidth + 8.0f;
    const double framesPerPixel = 6.0 * reader.getFrameRate() / (double) (right - left);
    auto xOf = [&] (double frame) { return right - (float) ((pos - frame) / framesPerPixel); };
    juce::Path sung, tuned;
    {
        bool penSung = false, penTuned = false;
        int laneNote = 0;
        double laneStart = 0.0;
        auto lane = [&] (double end)
        {
            if (laneNote <= 0) return;
            const float x0 = juce::jmax (left, xOf (laneStart)), x1 = xOf (end), y = yOf ((float) laneNote), a = rowAlpha (y) * (on ? 1.0f : 0.4f);
            if (x1 - x0 < 2.0f || a <= 0.0f) return;
            const juce::Rectangle<float> r (x0, y - h * 0.5f + 1.5f, x1 - x0, h - 3.0f);
            g.setColour (accent.withAlpha (0.13f * a));
            g.fillRoundedRectangle (r, 5.0f);
            g.setColour (accent.withAlpha (0.10f * a));
            g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        };
        const uint32_t begin = reader.begin(), end = reader.end();
        const double oldest = pos - (double) (right - left) * framesPerPixel - 2.0;
        uint32_t f = begin;
        if ((double) begin < oldest) f = (uint32_t) oldest;
        float before = 0.0f;
        for (; f < end && (double) f <= pos; ++f)
        {
            const auto& frame = reader.at (f);
            const float x = xOf ((double) f);
            const int target = juce::roundToInt (frame.detDb);
            const bool voiced = frame.inDb > 1.0f;
            if (target != laneNote || ! voiced)
            {
                lane ((double) f);
                laneNote = voiced ? target : 0;
                laneStart = (double) f;
            }
            if (! voiced) { penSung = penTuned = false; before = 0.0f; continue; }
            if (before > 0.0f && std::abs (frame.inDb - before) > 5.0f) penSung = penTuned = false;
            before = frame.inDb;
            const float ys = yOf (frame.inDb), yt = yOf (frame.outDb);
            if (penSung) sung.lineTo (x, ys); else { sung.startNewSubPath (x, ys); penSung = true; }
            if (penTuned) tuned.lineTo (x, yt); else { tuned.startNewSubPath (x, yt); penTuned = true; }
        }
        lane (pos);
    }
    g.saveState();
    g.reduceClipRegion (juce::Rectangle<float> (left, 0.0f, right - left + 2.0f, floor + 24.0f).toNearestInt());
    g.setColour (t.text.withAlpha (on ? 0.38f : 0.7f));
    g.strokePath (sung, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    if (on) st::paint::glowStroke (g, tuned, accent, 2.4f, 7.0f);
    g.restoreState();

    // the traces fade in from the keyboard
    g.setGradientFill (juce::ColourGradient (t.bg0, keyWidth, 0.0f, t.bg0.withAlpha (0.0f), keyWidth + 90.0f, 0.0f, false));
    g.fillRect (keyWidth, 0.0f, 90.0f, floor + 30.0f);

    // keyboard
    for (int n = first; n <= last; ++n)
    {
        const float y = yOf ((float) n), a = rowAlpha (y);
        if (a <= 0.0f) continue;
        static constexpr bool black[] = { false, true, false, true, false, false, true, false, true, false, true, false };
        const int pc = ((n % 12) + 12) % 12;
        const bool in = stvox::contains (mask, n), isHover = n == hoverNote;
        const auto r = juce::Rectangle<float> (-6.0f, y - h * 0.5f + 1.0f, black[pc] ? 44.0f : keyWidth, h - 2.0f);
        auto key = black[pc] ? juce::Colour (0xff29292d) : juce::Colour (0xff8c8c92);
        if (! in) key = key.withMultipliedAlpha (0.28f);
        if (isHover) key = key.brighter (0.25f).withMultipliedAlpha (1.4f);
        g.setGradientFill (juce::ColourGradient (key.withMultipliedAlpha (a * 0.55f), 0.0f, 0.0f, key.withMultipliedAlpha (a), r.getRight(), 0.0f, false));
        g.fillRoundedRectangle (r, 4.0f);
        const bool sounding = presence.current > 0.3f && n == proc.getEngine().tune.meterTarget.load();
        if (sounding)
        {
            g.setColour (accent.withAlpha (0.85f * a * presence.current));
            g.fillRoundedRectangle (r, 4.0f);
        }
        if (pc == 0 || isHover || (in && proc.getScale() != Scale::chromatic))
        {
            g.setFont (st::fonts::semibold (10.0f));
            g.setColour ((black[pc] || ! in ? t.textDim : juce::Colour (0xff141416)).withMultipliedAlpha (a * (in ? 1.0f : 0.8f)));
            g.drawText (noteName (n, pc == 0), r.withTrimmedLeft (10.0f).withTrimmedRight (6.0f), juce::Justification::centredRight, false);
        }
    }

    // the note being sung, at the head of its trace
    if (presence.current > 0.02f && tagY > 0.0f)
    {
        const auto tag = juce::Rectangle<float> (40.0f, 20.0f).withCentre ({ right + 30.0f, juce::jlimit (16.0f, floor - 8.0f, tagY) });
        g.setColour ((on ? accent : t.textDim).withAlpha (0.16f * presence.current));
        g.fillRoundedRectangle (tag, 5.0f);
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

juce::Rectangle<float> DynamicsDisplay::pill (int line) const
{
    const auto all = lines();
    const auto& l = all[(size_t) line];
    const float w = 142.0f;
    return juce::Rectangle<float> (w, 24.0f).withCentre ({ 18.0f + w * 0.5f + (line == 1 ? w + 10.0f : 0.0f), juce::jlimit (16.0f, (float) getHeight() - 16.0f, yOf (l.db)) });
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
        repaint();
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
    if (dragged < 10) { setLine (dragged, dbAt (e.position.y + grabOffset)); repaint(); return; }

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
    repaint();
}

void DynamicsDisplay::mouseUp (const juce::MouseEvent&)
{
    if (dragParam == nullptr) return;
    if (dragged == 12) proc.param (ids::essHigh).endChangeGesture();
    dragParam->endChangeGesture();
    dragParam = nullptr;
    dragged = -1;
    repaint();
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
    if (module == Module::gate) openLight += ((proc.getEngine().gate.meterOpen.load() ? 1.0f : 0.0f) - openLight) * (1.0f - std::exp (-18.0f * (float) dt));

    const double framesPerPixel = 5.0 * reader.getFrameRate() / (double) juce::jmax (1, getWidth());
    const float grTop = 0.0f, grSpan = (floor - 40.0f) * 0.7f;
    const float most = module == Module::gate ? 60.0f : 24.0f;
    paths.build (reader, scroll.getPosition(), -4.0f, (float) getWidth() + 2.0f, framesPerPixel,
                 [this] (float db) { const float y = yOf (db); return db <= lowest() + 0.5f ? (float) getHeight() : y; },
                 [=] (float db) { return grTop + grSpan * juce::jlimit (0.0f, 1.0f, std::abs (juce::jmin (0.0f, db)) / most); },
                 (float) getHeight(), grTop);
    repaint();
}

void DynamicsDisplay::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto accent = style::moduleColour (module);
    const float w = (float) getWidth(), right = w - 54.0f, bottom = (float) getHeight();
    const auto s = proc.readSettings();
    const bool on = module == Module::gate ? s.gate.on : module == Module::deEsser ? s.ess.on : s.comp.on;
    const float life = on ? 1.0f : 0.4f;

    // level scale
    for (float db = 0.0f; db > lowest(); db -= 12.0f)
    {
        const float y = yOf (db);
        st::paint::fadedLine (g, { 0.0f, y }, { w, y }, juce::Colours::white.withAlpha (0.05f), 1.0f, 0.25f);
    }

    // the voice in grey; in colour: what passes the gate, the esses in the band, nothing for the compressor
    const bool ess = module == Module::deEsser, comp = module == Module::compressor;
    const auto grey = t.spectrum;
    g.setGradientFill (juce::ColourGradient (grey.withAlpha ((comp ? 0.42f : 0.30f) * life), 0.0f, 20.0f, grey.withAlpha (0.06f * life), 0.0f, bottom, false));
    g.fillPath (comp ? paths.outFill : paths.inFill);
    if (comp)
    {
        g.setColour (grey.brighter (0.4f).withAlpha (0.55f * life));
        g.strokePath (paths.outLine, juce::PathStrokeType (1.1f, juce::PathStrokeType::curved));
    }
    else
    {
        juce::ColourGradient body (accent.withAlpha (0.9f * life), 0.0f, 20.0f, accent.darker (1.2f).withAlpha (0.2f * life), 0.0f, bottom, false);
        body.addColour (0.5, accent.withMultipliedBrightness (0.8f).withAlpha (0.5f * life));
        g.setGradientFill (body);
        g.fillPath (paths.outFill);
        g.setColour (accent.brighter (0.4f).withAlpha (0.8f * life));
        g.strokePath (paths.outLine, juce::PathStrokeType (1.1f, juce::PathStrokeType::curved));
    }

    // what is taken away, hanging from the top
    const auto red = reductionColour();
    g.setGradientFill (juce::ColourGradient (red.withAlpha (0.34f * life), 0.0f, 0.0f, red.withAlpha (0.08f * life), 0.0f, (floor - 40.0f) * 0.7f, false));
    g.fillPath (paths.grFill);
    g.setColour (red.withAlpha (life));
    g.strokePath (paths.grLine, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // the scale stays readable over the newest notes
    g.setGradientFill (juce::ColourGradient (t.bg0.withAlpha (0.0f), right - 30.0f, 0.0f, t.bg0.withAlpha (0.8f), w, 0.0f, false));
    g.fillRect (right - 30.0f, 0.0f, w - right + 30.0f, bottom);
    for (float db = 0.0f; db > lowest(); db -= 12.0f)
        drawValue (g, juce::String (juce::roundToInt (db)), "", { right, yOf (db) - 8.0f, 42.0f, 16.0f }, 10.5f, juce::Justification::right, t.textFaint.brighter (0.2f));

    // history emerges from the dark on the left
    g.setGradientFill (juce::ColourGradient (t.bg0.withAlpha (0.9f), 0.0f, 0.0f, t.bg0.withAlpha (0.0f), 120.0f, 0.0f, false));
    g.fillRect (0.0f, 0.0f, 120.0f, bottom);

    // thresholds
    const auto all = lines();
    for (int i = (int) all.size(); --i >= 0;)
    {
        const auto& l = all[(size_t) i];
        const float y = yOf (l.db);
        const bool active = hover == i || dragged == i;
        const float dashes[] = { 2.0f, 4.0f };
        g.setColour (t.curve.withAlpha ((active ? 0.8f : l.strong ? 0.5f : 0.28f)));
        g.drawDashedLine ({ pill (i).getRight() + 6.0f, y, right - 8.0f, y }, dashes, 2, l.strong ? 1.6f : 1.2f);
        drawGrip (g, pill (i), l.text, accent, active);
    }

    if (ess)
    {
        // the band it listens to, on its own small frequency axis
        const auto r = ribbon();
        g.setColour (juce::Colours::black.withAlpha (0.42f));
        g.fillRoundedRectangle (r, 6.0f);
        const float lo = ribbonX (s.ess.lowHz), hi = ribbonX (juce::jmax (s.ess.highHz, s.ess.lowHz * 1.05f));
        const juce::Rectangle<float> band (lo, r.getY(), hi - lo, r.getHeight());
        const float depth = juce::jlimit (0.0f, 1.0f, -reduction / juce::jmax (1.0f, DeEsser::maxReductionDb (s.ess.intensity)));
        g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.45f + 0.4f * depth), 0.0f, r.getY(), accent.withAlpha (0.16f + 0.4f * depth), 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (band, 5.0f);
        for (float x : { lo, hi })
        {
            g.setColour (t.text.withAlpha ((hover == 10 && x < hi) || (hover == 11 && x > lo) || hover == 12 ? 1.0f : 0.75f));
            g.fillRoundedRectangle (x - 1.5f, r.getY() - 3.0f, 3.0f, r.getHeight() + 6.0f, 1.5f);
        }
        g.setFont (st::fonts::medium (10.0f));
        for (float hz : { 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
        {
            const float x = ribbonX (hz);
            if (std::abs (x - lo) < 13.0f || std::abs (x - hi) < 13.0f) continue;
            g.setColour (t.text.withAlpha (hz > s.ess.lowHz && hz < s.ess.highHz ? 0.85f : 0.4f));
            g.drawText (juce::String (juce::roundToInt (hz / 1000.0f)) + "k", juce::Rectangle<float> (36.0f, r.getHeight()).withCentre ({ juce::jlimit (r.getX() + 12.0f, r.getRight() - 14.0f, x), r.getCentreY() }),
                        juce::Justification::centred, false);
        }
    }

    // readout
    const auto corner = juce::Rectangle<float> (right - 190.0f, 12.0f, 178.0f, 30.0f);
    if (module == Module::gate)
    {
        const auto tag = corner.withLeft (corner.getRight() - 84.0f).withHeight (22.0f);
        if (! (s.gate.openDb > limits::gateOff + 0.05f && on)) drawTag (g, "Gate off", tag, t.textFaint);
    }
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

juce::Colour SpectrumDisplay::bandColour (int band)
{
    static const juce::uint32 colours[] = { 0xff9c8bff, 0xff6aa8ff, 0xff58d1d8, 0xff6fdb9b, 0xffd9dc6a, 0xffffc065, 0xffff8f6b, 0xffff6f9c };
    return juce::Colour (colours[juce::jlimit (0, 7, band)]);
}

float SpectrumDisplay::getRange() const { return (float) (double) proc.uiState.getProperty (kEqRange, 12.0); }
void SpectrumDisplay::setRange (float db) { proc.uiState.setProperty (kEqRange, db, nullptr); gainRange.setTarget (db); }

void SpectrumDisplay::selectBand (int b)
{
    b = juce::jlimit (0, (int) eqband::count - 1, b);
    if (b == selected) return;
    selected = b;
    if (onBandSelected) onBandSelected (b);
    repaint();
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
    if (module != Module::saturation) before.update (dt);
    after.update (dt);
    if (module == Module::eq) gainRange.tick (dt, 12.0f);
    sweep += (float) dt;
    if (module == Module::shape)
        for (int b = 0; b < Shape::kDynBands; ++b)
        {
            const float v = proc.getEngine().shape.meterDynamics[(size_t) b].load();
            dyn[(size_t) b] += (v - dyn[(size_t) b]) * (1.0f - std::exp (-22.0f * (float) dt));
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
    }
    repaint();
}

juce::Path SpectrumDisplay::curve (const std::function<float (double hz)>& db) const
{
    juce::Path p;
    const auto r = plot();
    bool first = true;
    for (float x = r.getX(); x <= r.getRight() + 0.5f; x += 3.0f)
    {
        const float y = yOfGain (juce::jlimit (-60.0f, 60.0f, db (hzAt (x))));
        if (first) p.startNewSubPath (x, y); else p.lineTo (x, y);
        first = false;
    }
    return p;
}

void SpectrumDisplay::paintGrid (juce::Graphics& g, bool gains) const
{
    const auto& t = st::Theme::get();
    const auto r = plot();
    const float bottom = (float) getHeight();
    for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 })
    {
        const float x = xOf (hz);
        st::paint::fadedLine (g, { x, 0.0f }, { x, bottom }, juce::Colours::white.withAlpha (0.05f), 1.0f, 0.3f);
        g.setFont (st::fonts::medium (10.0f));
        g.setColour (t.textFaint);
        g.drawText (hz >= 1000.0 ? juce::String (juce::roundToInt (hz / 1000.0)) + "k" : juce::String (juce::roundToInt (hz)),
                    juce::Rectangle<float> (40.0f, 12.0f).withCentre ({ x, 14.0f }), juce::Justification::centred, false);
    }
    if (! gains) return;
    const float step = gainRange.current > 18.0f ? 12.0f : 6.0f;
    for (float db = -24.0f; db <= 24.0f; db += step)
    {
        if (std::abs (db) > gainRange.current - 1.0f) continue;
        const float y = yOfGain (db);
        st::paint::fadedLine (g, { 0.0f, y }, { r.getRight() - 46.0f, y }, juce::Colours::white.withAlpha (juce::approximatelyEqual (db, 0.0f) ? 0.14f : 0.05f), 1.0f, 0.25f);
        drawValue (g, (db > 0.0f ? "+" : "") + juce::String (juce::roundToInt (db)), "", { r.getRight() - 42.0f, y - 8.0f, 32.0f, 16.0f }, 10.5f, juce::Justification::right, t.textFaint);
    }
}

void SpectrumDisplay::paintSpectrum (juce::Graphics& g, juce::Colour c, float strength) const
{
    const juce::Rectangle<float> r (0.0f, 8.0f, (float) getWidth(), (float) getHeight() + 30.0f);
    const auto fill = after.createPath (r, -96.0f, -8.0f, 20.0f, 20000.0f, true);
    juce::ColourGradient body (c.withAlpha (0.55f * strength), 0.0f, r.getY() + 20.0f, c.darker (1.5f).withAlpha (0.10f * strength), 0.0f, r.getBottom(), false);
    body.addColour (0.5, c.withMultipliedBrightness (0.75f).withAlpha (0.30f * strength));
    g.setGradientFill (body);
    g.fillPath (fill);
    g.setColour (c.brighter (0.3f).withAlpha (0.55f * strength));
    g.strokePath (after.createPath (r, -96.0f, -8.0f, 20.0f, 20000.0f, false), juce::PathStrokeType (1.1f));
    if (module == Module::saturation) return;
    g.setColour (st::Theme::get().text.withAlpha (0.16f));
    g.strokePath (before.createPath (r, -96.0f, -8.0f, 20.0f, 20000.0f, false), juce::PathStrokeType (1.0f));
}

void SpectrumDisplay::paint (juce::Graphics& g)
{
    const auto s = proc.readSettings();
    const bool on = module == Module::shape ? s.shape.on : module == Module::eq ? s.eq.on : s.sat.on;
    if (module == Module::saturation && on && s.sat.mix > 0.001f)
    {
        // grey where the voice stays clean, red where it is driven
        const int x = juce::roundToInt (s.sat.lowCut > 20.5f ? xOf (s.sat.lowCut) : 0.0f);
        g.saveState();
        g.reduceClipRegion (0, 0, x, getHeight());
        paintSpectrum (g, st::Theme::get().spectrum, 0.6f);
        g.restoreState();
        g.saveState();
        g.reduceClipRegion (x, 0, getWidth() - x, getHeight());
        paintSpectrum (g, style::moduleColour (module), 0.55f + 0.45f * s.sat.mix);
        g.restoreState();
    }
    else paintSpectrum (g, st::Theme::get().spectrum, on ? 0.6f : 0.35f);
    paintGrid (g, module != Module::saturation);
    if (module == Module::shape) paintShape (g);
    else if (module == Module::eq) paintEq (g);
    else paintSaturation (g);
}

//==============================================================================
void SpectrumDisplay::paintShape (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto accent = style::moduleColour (Module::shape);
    auto& shape = proc.getEngine().shape;
    const auto s = proc.readSettings().shape;
    const auto r = plot();
    const bool known = shape.hasMeasured(), busy = shape.isAnalysing();
    const auto voice = shape.measured();

    // the voice as it was measured and where it should go (levels relative to each other, +-15 dB around their mean)
    const auto target = known ? ShapeTargets::fitted (s.target, voice) : ShapeTargets::curve (s.target);
    float mean = 0.0f;
    for (int b = 3; b < 20; ++b) mean += target[(size_t) b] / 17.0f;
    auto levelCurve = [&] (const ShapeCurve& c)
    {
        return curve ([&] (double hz)
        {
            const double edge = juce::jlimit (70.0, 17500.0, hz);
            return (Shape::curveAt (c, edge) - mean) * 0.62f - 1.0f;
        });
    };
    auto goal = levelCurve (target);
    const float dashes[] = { 5.0f, 5.0f };
    juce::Path dashed;
    juce::PathStrokeType (1.5f).createDashedStroke (dashed, goal, dashes, 2);
    juce::ColourGradient sides (t.text.withAlpha (0.0f), r.getX() + 20.0f, 0.0f, t.text.withAlpha (0.0f), r.getRight() - 20.0f, 0.0f, false);
    sides.addColour (0.2, t.text.withAlpha (0.42f));
    sides.addColour (0.8, t.text.withAlpha (0.42f));
    g.setGradientFill (sides);
    g.fillPath (dashed);
    if (known)
    {
        juce::ColourGradient body (t.spectrum.withAlpha (0.0f), r.getX() + 20.0f, 0.0f, t.spectrum.withAlpha (0.0f), r.getRight() - 20.0f, 0.0f, false);
        body.addColour (0.2, t.spectrum.withAlpha (0.6f));
        body.addColour (0.8, t.spectrum.withAlpha (0.6f));
        g.setGradientFill (body);
        g.strokePath (levelCurve (voice), juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));
    }

    // the correction, with what Dynamics does on top right now
    const auto eqCurve = Shape::correction (voice, known, s);
    auto correctionAt = [&] (double hz) { return Shape::curveAt (eqCurve, hz); };
    auto line = curve ([&] (double hz) { return correctionAt (hz); });
    float busiest = 0.0f;
    for (float v : dyn) busiest = juce::jmax (busiest, std::abs (v));
    if (busiest > 0.1f)
    {
        auto moving = curve ([&] (double hz)
        {
            const double pos = juce::jlimit (0.0, (double) (Shape::kDynBands - 1), (Shape::kDynBands - 1) * std::log (hz / 60.0) / std::log (300.0));
            const int i = juce::jmin ((int) pos, Shape::kDynBands - 2);
            const float f = (float) (pos - i);
            return correctionAt (hz) + dyn[(size_t) i] + f * (dyn[(size_t) i + 1] - dyn[(size_t) i]);
        });
        juce::Path area (moving);
        for (float x = r.getRight(); x >= r.getX() - 0.5f; x -= 3.0f) area.lineTo (x, yOfGain (correctionAt (hzAt (x))));
        area.closeSubPath();
        g.setColour (reductionColour().withAlpha (0.45f));
        g.fillPath (area);
    }
    const bool flat = std::all_of (eqCurve.begin(), eqCurve.end(), [] (float v) { return std::abs (v) < 0.05f; });
    if (! flat)
    {
        juce::Path area (line);
        area.lineTo (r.getRight(), yOfGain (0.0f));
        area.lineTo (r.getX(), yOfGain (0.0f));
        area.closeSubPath();
        g.setColour (accent.withAlpha (s.on ? 0.24f : 0.08f));
        g.fillPath (area);
    }
    st::paint::glowStroke (g, line, accent.withAlpha (s.on ? 1.0f : 0.4f), 2.2f, 6.0f);

    if (known && ! busy)
    {
        // legend
        float x = 24.0f;
        const float y = floor - 22.0f;
        for (auto [name, colour] : { std::pair<const char*, juce::Colour> { "Your voice", t.spectrum }, { "Target", t.text }, { "Correction", accent } })
        {
            g.setColour (colour.withAlpha (0.8f));
            g.fillRoundedRectangle (x, y - 1.0f, 12.0f, 2.0f, 1.0f);
            g.setColour (t.textDim);
            g.setFont (st::fonts::medium (11.0f));
            g.drawText (name, juce::Rectangle<float> (x + 18.0f, y - 8.0f, 80.0f, 16.0f), juce::Justification::centredLeft, false);
            x += 30.0f + st::fonts::stringWidth (st::fonts::medium (11.0f), name) + 8.0f;
        }
    }

    const juce::Rectangle<float> middle (0.0f, 40.0f, (float) getWidth(), floor - 80.0f);
    if (busy)
    {
        const float progress = shape.progress();
        drawHint (g, progress < 0.02f ? "Sing or play your vocal" : "Listening to your voice", "About ten seconds of singing is enough; pauses don't count", middle);
        const auto bar = juce::Rectangle<float> (260.0f, 5.0f).withCentre ({ middle.getCentreX(), middle.getCentreY() + 38.0f });
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRoundedRectangle (bar, 2.5f);
        g.setColour (accent);
        g.fillRoundedRectangle (bar.withWidth (juce::jmax (5.0f, bar.getWidth() * progress)), 2.5f);
        const float glow = 0.5f + 0.5f * std::sin (sweep * 4.0f);
        g.setColour (accent.withAlpha (0.25f + 0.4f * glow));
        const float end = bar.getX() + bar.getWidth() * progress;
        g.fillEllipse (end - 5.0f, bar.getCentreY() - 5.0f, 10.0f, 10.0f);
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
    const auto r = plot();

    // every band's own curve, the selected one in colour
    for (int b = 0; b < eqband::count; ++b)
    {
        const auto& band = s.eq.bands[(size_t) b];
        const bool flat = ! eqband::isCut (b) && std::abs (band.gainDb * s.eq.scale) < 0.05f;
        if (! band.on || flat) continue;
        const bool front = b == selected || b == hover;
        auto path = curve ([&] (double hz) { return (float) VocalEq::magnitudeDb (b, band, s.eq.scale, hz); });
        path.lineTo (r.getRight(), yOfGain (0.0f));
        path.lineTo (r.getX(), yOfGain (0.0f));
        path.closeSubPath();
        g.setColour (bandColour (b).withAlpha (front ? 0.22f : 0.09f));
        g.saveState();
        g.reduceClipRegion (0, 0, getWidth(), juce::roundToInt (floor + 20.0f));
        g.fillPath (path);
        g.restoreState();
    }

    auto total = curve ([&] (double hz)
    {
        double db = 0.0;
        for (int b = 0; b < eqband::count; ++b) if (s.eq.bands[(size_t) b].on) db += VocalEq::magnitudeDb (b, s.eq.bands[(size_t) b], s.eq.scale, hz);
        return (float) db;
    });
    const auto accent = style::moduleColour (Module::eq);
    juce::Path area (total);
    area.lineTo (r.getRight(), yOfGain (0.0f));
    area.lineTo (r.getX(), yOfGain (0.0f));
    area.closeSubPath();
    g.saveState();
    g.reduceClipRegion (0, 0, getWidth(), juce::roundToInt (floor + 20.0f));
    g.setColour (accent.withAlpha (s.eq.on ? 0.26f : 0.08f));
    g.fillPath (area);
    st::paint::glowStroke (g, total, accent.brighter (0.25f).withAlpha (s.eq.on ? 1.0f : 0.4f), 2.1f, 6.0f);
    g.restoreState();

    for (int b = 0; b < eqband::count; ++b)
    {
        const auto& band = s.eq.bands[(size_t) b];
        const auto c = handle (b, s);
        const auto colour = bandColour (b);
        const bool sel = b == selected, over = b == hover || b == dragged;
        const float size = sel ? 10.5f : over ? 10.0f : 8.5f;
        if (sel || over)
        {
            g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.45f), c.x, c.y, colour.withAlpha (0.0f), c.x + 26.0f, c.y, true));
            g.fillEllipse (juce::Rectangle<float> (52.0f, 52.0f).withCentre (c));
        }
        const auto dot = juce::Rectangle<float> (size * 2.0f, size * 2.0f).withCentre (c);
        g.setColour (band.on ? colour : t.bg2);
        g.fillEllipse (dot);
        g.setColour (band.on ? juce::Colours::white.withAlpha (sel ? 0.9f : 0.25f) : colour.withAlpha (sel || over ? 0.9f : 0.45f));
        g.drawEllipse (dot.reduced (0.75f), sel ? 1.8f : 1.3f);
        g.setColour (band.on ? juce::Colour (0xff101012) : colour.withAlpha (0.8f));
        g.setFont (st::fonts::bold (10.5f));
        g.drawText (juce::String (b + 1), dot, juce::Justification::centred, false);
    }

    // what the selected (or hovered) band does, and its listen button
    const int shownBand = hover >= 0 ? hover : selected;
    {
        const auto& band = s.eq.bands[(size_t) shownBand];
        const auto c = handle (shownBand, s);
        static const char* slopes[] = { "6 dB/oct", "12 dB/oct", "24 dB/oct", "48 dB/oct" };
        const auto text = st::params::formatHz (band.freq) + (eqband::isCut (shownBand) ? juce::String ("   ") + slopes[band.slope]
                                                                                         : "   " + st::params::formatDb (band.gainDb * s.eq.scale, 1) + "   Q " + juce::String (band.q, 2))
                          + (band.on ? "" : "   off");
        const float w = st::fonts::stringWidth (st::fonts::semibold (11.5f), text) + 22.0f;
        const float above = c.y - 34.0f < 24.0f ? 34.0f : -30.0f;
        if (hover >= 0 || dragged >= 0)
            drawTag (g, text, juce::Rectangle<float> (w, 21.0f).withCentre ({ juce::jlimit (w * 0.5f + 8.0f, (float) getWidth() - w * 0.5f - 8.0f, c.x), c.y + above }), t.text);
    }
    if (hover == selected || hover == 100 || listening)
    {
        const auto lb = listenButton (s);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillEllipse (lb);
        st::icons::draw (g, st::icons::Icon::headphones, lb.reduced (4.5f), listening ? bandColour (selected) : t.text.withAlpha (hover == 100 ? 1.0f : 0.7f), 1.8f);
    }
}

//==============================================================================
void SpectrumDisplay::paintSaturation (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto accent = style::moduleColour (Module::saturation);
    const auto s = proc.readSettings().sat;

    // below the low cut the voice stays clean
    if (s.lowCut > 20.5f || hover == 0 || dragged == 0)
    {
        const float x = xOf (s.lowCut);
        g.setGradientFill (juce::ColourGradient (t.bg0.withAlpha (0.55f), 0.0f, 0.0f, t.bg0.withAlpha (0.28f), x, 0.0f, false));
        g.fillRect (0.0f, 0.0f, x, floor + 20.0f);
        st::paint::fadedLine (g, { x, 6.0f }, { x, floor + 10.0f }, t.curve.withAlpha (hover == 0 || dragged == 0 ? 0.9f : 0.5f), 1.4f, 0.2f);
        drawTag (g, s.lowCut <= 20.5f ? "Low Cut" : "Clean below " + st::params::formatHz (s.lowCut),
                 juce::Rectangle<float> (138.0f, 20.0f).withPosition (juce::jlimit (8.0f, (float) getWidth() - 146.0f, x + 8.0f), floor - 40.0f), t.textDim, 11.0f);
    }

    // the transfer curve: in from the left, out upward, with the voice riding on it
    const float size = juce::jmin (270.0f, (float) getHeight() - 52.0f);
    const auto box = juce::Rectangle<float> (size, size).withPosition ((float) getWidth() - size - 18.0f, 32.0f);
    g.setColour (t.bg0.withAlpha (0.78f));
    g.fillRoundedRectangle (box, 12.0f);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.drawRoundedRectangle (box.reduced (0.5f), 12.0f, 1.0f);
    const auto in = box.reduced (18.0f);
    st::paint::fadedLine (g, { in.getX(), in.getCentreY() }, { in.getRight(), in.getCentreY() }, juce::Colours::white.withAlpha (0.12f), 1.0f, 0.3f);
    st::paint::fadedLine (g, { in.getCentreX(), in.getY() }, { in.getCentreX(), in.getBottom() }, juce::Colours::white.withAlpha (0.12f), 1.0f, 0.3f);
    auto at = [&] (float x)
    {
        const float wet = Saturation::shape (s.type, s.drive, x);
        const float y = x + s.mix * (wet - x);
        return juce::Point<float> (in.getCentreX() + 0.5f * in.getWidth() * x, in.getCentreY() - 0.5f * in.getHeight() * juce::jlimit (-1.0f, 1.0f, y));
    };
    juce::Path plain, shaped;
    plain.startNewSubPath (in.getBottomLeft());
    plain.lineTo (in.getTopRight());
    const float dashes[] = { 3.0f, 4.0f };
    juce::Path dashed;
    juce::PathStrokeType (1.1f).createDashedStroke (dashed, plain, dashes, 2);
    g.setColour (t.text.withAlpha (0.25f));
    g.fillPath (dashed);
    for (int i = 0; i <= 120; ++i)
    {
        const auto p = at (-1.0f + (float) i / 60.0f);
        if (i == 0) shaped.startNewSubPath (p); else shaped.lineTo (p);
    }
    st::paint::glowStroke (g, shaped, t.curve.withAlpha (s.on ? 1.0f : 0.4f), 2.0f, 5.0f);
    const float level = juce::jlimit (0.0f, 1.0f, live);
    if (level > 0.003f)
    {
        juce::Path hot;
        for (int i = 0; i <= 80; ++i)
        {
            const auto p = at (level * (-1.0f + (float) i / 40.0f));
            if (i == 0) hot.startNewSubPath (p); else hot.lineTo (p);
        }
        st::paint::glowStroke (g, hot, accent, 3.4f, 9.0f);
        for (float x : { -level, level })
        {
            const auto p = at (x);
            g.setColour (t.text);
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (p));
        }
    }
    g.setFont (st::fonts::medium (10.0f));
    g.setColour (t.textFaint);
    g.drawText ("IN", juce::Rectangle<float> (24.0f, 12.0f).withCentre ({ in.getRight() - 6.0f, in.getCentreY() + 10.0f }), juce::Justification::centred, false);
    g.drawText ("OUT", juce::Rectangle<float> (28.0f, 12.0f).withCentre ({ in.getCentreX() + 17.0f, in.getY() + 5.0f }), juce::Justification::centred, false);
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
    repaint();
}

void SpectrumDisplay::mouseExit (const juce::MouseEvent&) { if (dragged < 0) { hover = -1; repaint(); } }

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
        repaint();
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
    repaint();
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
