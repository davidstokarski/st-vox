#include "Utility.h"

namespace stvox
{

//==============================================================================
namespace
{
    const char* const kSections[] = { "Correction", "Harmonies", "Effects" };

    /** Correction: a wandering pitch that snaps onto steps. Harmonies: one voice that fans out into five threads. Effects: a
        source and its echoes. Drawn on a grid of 1/0.6875 px; `lit` (0..1) brings in the colours of the open section. */
    void drawSection (juce::Graphics& g, int which, juce::Point<float> c, juce::Colour ink, float lit)
    {
        const juce::Graphics::ScopedSaveState state (g);
        g.addTransform (juce::AffineTransform::scale (0.6875f).translated (c));
        auto tint = [&] (juce::Colour to) { return ink.interpolatedWith (to.interpolatedWith (juce::Colours::white, 0.1f), lit); };
        auto stroke = [&g] (const juce::Path& p, float width) { g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); };
        if (which == 0)
        {
            juce::Path p;
            p.startNewSubPath (-22.0f, 8.0f);
            p.cubicTo (-18.0f, -8.0f, -13.0f, -8.0f, -10.0f, 4.0f);
            p.cubicTo (-7.0f, 16.0f, -3.0f, 14.0f, -1.0f, 6.0f);
            g.setColour (ink);
            stroke (p, 2.2f);
            g.setColour (tint (style::controlColour()));
            for (int i = 0; i < 3; ++i)
            {
                juce::Path step;
                step.startNewSubPath (2.0f + 8.0f * (float) i, 10.0f - 10.0f * (float) i);
                step.lineTo (8.0f + 8.0f * (float) i, 10.0f - 10.0f * (float) i);
                stroke (step, 3.4f);
            }
            return;
        }
        if (which == 1)
        {
            for (int i = -2; i <= 2; ++i)
            {
                const float y = 6.5f * (float) i;
                juce::Path p;
                p.startNewSubPath (-24.0f, 0.0f);
                p.cubicTo (-8.0f, 0.0f, -6.0f, y, 22.0f, y);
                g.setColour (i == 0 ? ink : tint (style::liveColour()));
                stroke (p, 2.0f);
            }
            return;
        }
        g.setColour (tint (style::controlColour()));
        g.fillEllipse (-17.0f, -5.0f, 10.0f, 10.0f);
        for (int i = 0; i < 3; ++i)
        {
            const float r = 10.0f + 8.0f * (float) i, from = juce::degreesToRadians (52.0f);
            juce::Path arc;
            arc.addCentredArc (-14.0f, 0.0f, r, r, 0.0f, from, juce::MathConstants<float>::pi - from, true);
            g.setColour (ink.withMultipliedAlpha (1.0f - 0.25f * (float) i));
            stroke (arc, 2.2f);
        }
    }
}

juce::String SectionTabs::switchId (int i) { return i == 0 ? ids::correctionOn : i == 1 ? ids::harmoniesOn : ids::effectsOn; }

SectionTabs::SectionTabs (StVoxProcessor& p) : proc (p)
{
    for (int i = 0; i < 3; ++i)
    {
        power[(size_t) i] = std::make_unique<PowerButton> (p, switchId (i), st::Theme::get().accent);
        power[(size_t) i]->setTooltip ("Switches the " + juce::String (kSections[i]) + " section on or off");
        addChildComponent (*power[(size_t) i]);
    }
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

juce::Rectangle<float> SectionTabs::tab (int i) const
{
    const float w = (float) cellWidth;
    return { (float) getWidth() * 0.5f + ((float) i - 1.5f) * w, 0.0f, w, (float) getHeight() };
}

int SectionTabs::tabAt (juce::Point<float> p) const
{
    for (int i = 0; i < 3; ++i) if (tab (i).contains (p)) return i;
    return -1;
}

void SectionTabs::setSelected (Section s, bool animate)
{
    selected = s;
    light.setTarget ((float) (int) s);
    if (! animate) light.snap ((float) (int) s);
    repaint();
}

void SectionTabs::tick (double dt)
{
    int state = 0;
    for (int i = 0; i < 3; ++i) state = state * 2 + (isOn (proc, switchId (i)) ? 1 : 0);
    const bool moving = ! juce::exactlyEqual (light.current, light.target);
    if (moving) light.tick (dt, 15.0f);
    if (moving || state != lastState) { lastState = state; showPower(); repaint(); }
}

void SectionTabs::resized()
{
    for (int i = 0; i < 3; ++i)
        power[(size_t) i]->setBounds (juce::Rectangle<float> (22.0f, 22.0f).withCentre ({ tab (i).getCentreX() + 32.0f, 22.0f }).toNearestInt());
}

void SectionTabs::showPower()
{
    for (int i = 0; i < 3; ++i) power[(size_t) i]->setVisible (hover == i || ! isOn (proc, switchId (i)));
}

void SectionTabs::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    style::paintUnderline (g, tab (0).getCentreX() + light.current * tab (0).getWidth(), 79.6f, 23.9f, 5.5f, 3, style::controlColour(), 1.2f);
    for (int i = 0; i < 3; ++i)
    {
        // the colours follow the lines over to the open section
        const float lit = smoothstep (1.0f - std::abs (light.current - (float) i));
        const float there = isOn (proc, switchId (i)) ? 1.0f : 0.5f;
        auto ink = [&] (juce::Colour quiet) { return (hover == i ? quiet.interpolatedWith (t.text, 0.65f) : quiet).interpolatedWith (t.text, lit).withMultipliedAlpha (there); };
        drawSection (g, i, { tab (i).getCentreX(), 32.3f }, ink (juce::Colour (0xff7d7b85)), lit * there);
        g.setFont (st::fonts::semibold (12.5f));
        g.setColour (ink (t.textFaint));
        g.drawText (kSections[i], tab (i).withTop (53.0f).withHeight (17.0f), juce::Justification::centred, false);
    }
}

void SectionTabs::mouseExit (const juce::MouseEvent&)
{
    if (isMouseOver (true)) return;             // onto a power symbol
    hover = -1;
    showPower();
    repaint();
}

void SectionTabs::mouseMove (const juce::MouseEvent& e)
{
    const int now = tabAt (e.position);
    if (now == hover) return;
    hover = now;
    showPower();
    setTooltip (now < 0 ? juce::String() : juce::String (kSections[now]) + ": click to open, double-click to switch the whole section on or off");
    repaint();
}

void SectionTabs::mouseDown (const juce::MouseEvent& e)
{
    if (const int i = tabAt (e.position); i >= 0 && onSelect) onSelect ((Section) i);
}

void SectionTabs::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (const int i = tabAt (e.position); i >= 0)
        setParams (proc, juce::String (kSections[i]) + (isOn (proc, switchId (i)) ? "  off" : "  on"), { { switchId (i), isOn (proc, switchId (i)) ? 0.0f : 1.0f } });
}

//==============================================================================
void UprightMeter::Held::update (float now, float dt)
{
    if (now >= db) { db = now; age = 0.0f; }
    else if ((age += dt) > 1.2f) db = juce::jmax (now, db - 24.0f * dt);
}

void UprightMeter::update (float left, float right, double dt)
{
    bool moved = false;
    if (kind == Kind::level)
    {
        for (auto [m, held, db] : { std::tuple<Ballistics*, Held*, float> { &a, &peakA, left }, { &b, &peakB, right } })
        {
            m->update (db, dt);
            held->update (m->db, (float) dt);
        }
        // only what can be seen: below its lower end the level goes on falling
        const std::array<float, 4> now { juce::jmax (lowest, a.db), juce::jmax (lowest, b.db), juce::jmax (lowest, peakA.db), juce::jmax (lowest, peakB.db) };
        moved = ! std::equal (now.begin(), now.end(), seen.begin(), [] (float x, float y) { return std::abs (x - y) <= 0.01f; });
        if (moved) seen = now;
    }
    else
    {
        const float next = left < reduction ? left : reduction + (left - reduction) * (1.0f - std::exp (-9.0f * (float) dt));
        moved = std::abs (next - reduction) > 0.01f;
        if (moved) reduction = next;
    }
    if (moved) repaint();
}

void UprightMeter::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    auto r = getLocalBounds().toFloat();
    if (kind == Kind::level)
    {
        constexpr float w = 4.8f, lo = lowest;
        for (int i = 0; i < 2; ++i)
        {
            const auto& m = i == 0 ? a : b;
            const auto& held = i == 0 ? peakA : peakB;
            const auto bar = juce::Rectangle<float> (i == 0 ? r.getX() : r.getRight() - w, r.getY(), w, r.getHeight());
            g.setColour (juce::Colours::black.withAlpha (0.5f));
            g.fillRoundedRectangle (bar, w * 0.5f);
            if (const float n = m.norm (lo, 0.0f); n > 0.01f)
            {
                const auto fill = bar.withTop (bar.getBottom() - bar.getHeight() * n);
                g.setGradientFill (juce::ColourGradient (juce::Colour (0xffe8e6ee).withAlpha (0.9f), 0.0f, fill.getY(), juce::Colour (0xff8d8b96).withAlpha (0.45f), 0.0f, fill.getBottom(), false));
                g.fillRoundedRectangle (fill, juce::jmin (w, fill.getHeight()) * 0.5f);
            }
            if (const float n = juce::jlimit (0.0f, 1.0f, 1.0f - held.db / lo); n > 0.02f)
            {
                g.setColour (held.db > -0.1f ? t.danger : t.silkMark);
                g.fillRoundedRectangle (bar.withHeight (1.4f).withY (juce::jlimit (bar.getY(), bar.getBottom() - 1.4f, bar.getBottom() - bar.getHeight() * n - 0.7f)), 0.7f);
            }
        }
        return;
    }
    const auto bar = r.removeFromLeft (5.5f);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (bar, 2.75f);
    if (const float n = juce::jlimit (0.0f, 1.0f, -reduction / 12.0f); n > 0.002f)
    {
        g.setColour (style::reductionColour().withAlpha (juce::jmin (1.0f, n * 30.0f)));
        g.fillRoundedRectangle (bar.withHeight (juce::jmax (bar.getWidth(), bar.getHeight() * n)), 2.75f);
    }
    numbers.paint (g, *this, getLocalBounds(), {}, [&] (juce::Graphics& into)
    {
        into.setFont (st::fonts::medium (10.4f));
        into.setColour (t.textFaint);
        for (int db : { 0, 3, 6, 12 })
        {
            const float y = bar.getY() + 3.4f + (bar.getHeight() - 8.3f) * (float) db / 12.0f;
            into.drawText (juce::String (db), juce::Rectangle<float> (14.0f, 12.0f).withCentre ({ r.getX() + 9.5f, y }), juce::Justification::centred, false);
        }
    });
}

//==============================================================================
void KeyPill::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat();
    const bool over = isMouseOver();
    const float round = r.getHeight() * 0.5f;
    g.setColour (juce::Colour (0xff0a090c).withAlpha (0.5f));
    g.fillRoundedRectangle (r, round);
    g.setColour (juce::Colours::white.withAlpha (over ? 0.24f : 0.13f));
    g.drawRoundedRectangle (r.reduced (0.35f), round - 0.35f, 0.7f);
    style::paintChevron (g, { r.getRight() - 12.4f, r.getCentreY() }, over ? t.text : t.textDim);
    g.setFont (st::fonts::semibold (12.5f));
    g.setColour (t.text);
    g.drawFittedText (param.getCurrentValueAsText(), r.withTrimmedLeft (10.3f).withTrimmedRight (19.5f).toNearestInt(), juce::Justification::centredLeft, 1, 0.75f);
}

KeyEar::KeyEar (StVoxProcessor& p) : proc (p)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Detect the key: play or sing, and ST Vox sets the key and scale once it is clear, after 8 to 25 seconds of singing. Click again to decide with what it has heard so far.");
}

void KeyEar::tick (double dt)
{
    const bool now = proc.getKeyFinder().isListening();
    if (now) phase += dt;
    if (now || now != busy) repaint();
    busy = now;
}

void KeyEar::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto c = getLocalBounds().toFloat().getCentre();
    g.setColour (busy ? style::liveColour() : isMouseOver() ? t.text : t.textDim);
    static constexpr float bars[] = { 4.0f, 9.0f, 13.0f, 7.0f, 4.0f };
    for (int i = 0; i < 5; ++i)
    {
        const float h = busy ? 3.0f + (bars[i] - 1.0f) * (0.5f + 0.5f * (float) std::sin (phase * 9.0 + i * 1.9)) : bars[i];
        g.fillRoundedRectangle (juce::Rectangle<float> (1.5f, h).withCentre ({ c.x + 3.1f * (float) (i - 2), c.y }), 0.75f);
    }
}

void KeyEar::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (proc.getKeyFinder().isListening()) proc.finishKeyDetection(); else proc.startKeyDetection();
    repaint();
}

KeyProgress::KeyProgress (StVoxProcessor& p, bool a) : proc (p), always (a)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    outcome = p.getKeyOutcome();
    if (! always) setVisible (false);
}

void KeyProgress::tick (double dt)
{
    const auto& finder = proc.getKeyFinder();
    const bool busy = finder.isListening();
    if (const auto now = proc.getKeyOutcome(); now != outcome)
    {
        outcome = now;
        message = now == KeyFinder::Outcome::unclear ? 5.0 : 0.0;
    }
    message = juce::jmax (0.0, message - dt);
    const int state = busy ? 10 + juce::roundToInt (finder.progress() * 100.0f) : message > 0.0 ? 1 : 0;
    if (state != last)
    {
        last = state;
        setTooltip (busy ? "Listening to the voice. Click to decide with what it has heard so far."
                         : state == 1 ? "Too few different notes, or not all of one scale: the key stays as it was. Click to see the likeliest ones."
                                      : "Play or sing: ST Vox sets the key and scale once it is clear, after 8 to 25 seconds of singing");
        if (! always) setVisible (state != 0);
        repaint();
    }
}

void KeyProgress::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto& finder = proc.getKeyFinder();
    const auto r = getLocalBounds().toFloat();
    const bool busy = finder.isListening(), over = isMouseOver();
    const float round = r.getHeight() * 0.5f;
    g.setColour (juce::Colour (0xff0a090c).interpolatedWith (t.bg1, always ? 0.0f : 0.15f).withAlpha (always ? 0.5f : 1.0f));
    g.fillRoundedRectangle (r, round);
    if (busy)
    {
        const juce::Graphics::ScopedSaveState state (g);
        juce::Path clip;
        clip.addRoundedRectangle (r, round);
        g.reduceClipRegion (clip);
        const auto done = r.withWidth (r.getWidth() * finder.progress());
        g.setColour (style::liveColour().withAlpha (0.22f));
        g.fillRect (done);
        g.setColour (style::liveColour());
        g.fillRect (done.withTop (r.getBottom() - 1.7f));
    }
    g.setColour (juce::Colours::white.withAlpha (over ? 0.24f : 0.13f));
    g.drawRoundedRectangle (r.reduced (0.35f), round - 0.35f, 0.7f);

    const auto inside = r.reduced (10.3f, 0.0f);
    g.setFont (st::fonts::semibold (always ? 12.5f : 12.0f));
    g.setColour (t.text);
    if (! busy)
    {
        g.drawText (always ? "Detect the key from the voice" : "No clear key", inside, always ? juce::Justification::centred : juce::Justification::centredLeft, false);
        return;
    }
    g.drawText ("Listening " + juce::String (juce::roundToInt (finder.progress() * 100.0f)) + "%", inside, juce::Justification::centredLeft, false);
    if (! always) return;
    g.setColour (t.textDim);                     // what it looks like so far
    g.drawText (finder.getAnswers()[0].text(), inside, juce::Justification::centredRight, false);
}

void KeyProgress::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (proc.getKeyFinder().isListening()) proc.finishKeyDetection();
    else if (always) proc.startKeyDetection();
    else { message = 0.0; if (onShowAnswers) onShowAnswers(); }
}

void ReferencePitch::paint (juce::Graphics& g)
{
    if (valueEntry.isOpen()) return;
    const auto& t = st::Theme::get();
    g.setFont (st::fonts::semibold (12.5f));
    g.setColour (isMouseOver() || isMouseButtonDown() ? t.text : t.silkInk);
    g.drawText (param.getCurrentValueAsText(), getLocalBounds().withTrimmedRight (6), juce::Justification::centredRight, false);
}

//==============================================================================
namespace
{
    juce::Font titleFont() { return st::fonts::semibold (11.7f); }

    std::unique_ptr<st::Knob> valueKnob (StVoxProcessor& p, const juce::String& id, const char* label, const char* tip)
    {
        auto k = makeKnob (p, id, label, tip, st::Theme::get().accent);
        k->setShowValueAlways (true);
        return k;
    }
}

UtilityBar::UtilityBar (StVoxProcessor& p)
    : tabs (p), ground (*this), proc (p),
      input (valueKnob (p, ids::inputGain, "Input", "Input gain. Aim for peaks around -12 dB on the meter beside it.")),
      ceiling (valueKnob (p, ids::limiter, "Limiter", "Ceiling of the limiter")),
      output (valueKnob (p, ids::outputGain, "Output", "Output gain, after the limiter")),
      mode (p, ids::inputMode, "Stereo", "Mono", 1, "Mono: one voice (both inputs are summed). Stereo: for doubles, groups and finished stems; a stereo voice is tuned as one and keeps its image."),
      monitoring (p, ids::monitoring, "Mixing", "Tracking", 1, "Tracking: lowest latency, to sing through it. Mixing: best quality with latency compensation (Shape's Dynamics and harmony formants need it)."),
      reference (p.param (ids::refPitch), &p.undoManager), root (p.param (ids::root), &p.undoManager), scale (p.param (ids::scale), &p.undoManager),
      ear (p), progress (p, false),
      limiterOn (p, ids::limiterOn, {}, "Limiter: the last step, peaks never pass its ceiling")
{
    reference.setTooltip ("Reference pitch: the tuning of the A above middle C");
    root.setTooltip ("Root of the song's key");
    scale.setTooltip ("Scale of the song: Tune and the harmonies follow it");
    keys.setMinimal (true);
    keys.onClick = [this] { if (onEditScale) onEditScale(); };
    progress.onShowAnswers = keys.onClick;
    StillImage::keep (ground);
    addAndMakeVisible (ground);
    for (juce::Component* c : { (juce::Component*) &tabs, (juce::Component*) input.get(), (juce::Component*) ceiling.get(), (juce::Component*) output.get(), (juce::Component*) &mode,
                                (juce::Component*) &monitoring, (juce::Component*) &reference, (juce::Component*) &root, (juce::Component*) &scale, (juce::Component*) &keys, (juce::Component*) &limiterOn })
        ground.addAndMakeVisible (c);
    for (auto* m : { &inMeter, &outMeter, &limitMeter }) addAndMakeVisible (m);
    addAndMakeVisible (ear);
    addChildComponent (progress);
    static constexpr Lock order[] = { Lock::input, Lock::inputMode, Lock::monitoring, Lock::key, Lock::limiter, Lock::output };
    for (size_t i = 0; i < locks.size(); ++i)
    {
        locks[i] = std::make_unique<LockButton> (p, order[i]);
        ground.addChildComponent (*locks[i]);
    }
    for (auto* b : { &monitoringForAll, &keyForAll }) { b->setMinimal (true); ground.addChildComponent (b); }
    monitoringForAll.onClick = [this] { proc.copyToAllInstances (Lock::monitoring); };
    keyForAll.onClick = [this] { proc.copyToAllInstances (Lock::key); };
}

void UtilityBar::showTools()
{
    const float a = shown.current;
    for (auto& l : locks) { l->setVisible (a > 0.01f); l->setAlpha (a); }
    for (auto* b : { &monitoringForAll, &keyForAll }) { b->setVisible (a > 0.01f && others > 0); b->setAlpha (a); }
}

void UtilityBar::refreshLocks() { for (auto& l : locks) l->refresh(); }

void UtilityBar::tick (double dt)
{
    tabs.tick (dt);
    ear.tick (dt);
    progress.tick (dt);
    const auto a = proc.inputMeter.read(), b = proc.outputMeter.read();
    // the first reading holds the loudest peak since the last window was closed: not something to show as a held peak
    auto db = [this] (float v) { return started ? juce::Decibels::gainToDecibels (v, -100.0f) : -100.0f; };
    inMeter.update (db (a.peak[0]), db (proc.isStereoMode() ? a.peak[1] : a.peak[0]), dt);
    outMeter.update (db (b.peak[0]), db (b.peak[1]), dt);
    limitMeter.update (proc.getEngine().limiter.meterReductionDb.load(), 0.0f, dt);
    started = true;
    if ((lockClock += dt) > 0.2)
    {
        lockClock = 0.0;
        refreshLocks();
        if (const int now = (int) StVoxProcessor::getAllInstances().size() - 1; now != others)
        {
            others = now;
            const auto who = now == 1 ? juce::String ("the other ST Vox") : "all " + juce::String (now) + " other ST Vox";
            monitoringForAll.setTooltip ("Switch " + who + " in the session to the same monitoring");
            keyForAll.setTooltip ("Give " + who + " in the session this key and reference pitch");
            showTools();
        }
    }
    shown.setTarget (revealed || isMouseOver (true) ? 1.0f : 0.0f);
    if (! juce::exactlyEqual (shown.current, shown.target)) { shown.tick (dt, 14.0f); showTools(); }
}

void UtilityBar::paintGround (juce::Graphics& g)
{
    g.setColour (st::Theme::get().bg1.withAlpha (0.55f));
    g.fillRect (getLocalBounds());
    for (const auto& c : cells)
    {
        const auto r = c.area.toFloat().withHeight (14.0f);
        if (! g.getClipBounds().toFloat().intersects (r)) continue;
        g.setFont (titleFont());
        g.setColour (st::Theme::get().textDim);
        g.drawText (c.title, r, juce::Justification::centredLeft, false);
    }
    for (float x : dividers)
        st::paint::fadedLine (g, { x, 15.0f }, { x, 84.0f }, juce::Colours::white.withAlpha (0.14f), 0.7f, 0.3f);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRect (0.0f, (float) getHeight() - 0.7f, (float) getWidth(), 0.7f);
}

void UtilityBar::resized()
{
    ground.setBounds (getLocalBounds());
    dividers.clear();
    const int top = 10, w = getWidth(), edge = 18, gap = 13;                // gap: on both sides of a divider
    const int knobTop = 25, knobHeight = 62;
    // left and right of the sections mirror each other in width
    const int middle = SectionTabs::cellWidth * 3 + 12;
    tabs.setBounds ((w - middle) / 2, 0, middle, getHeight());
    auto place = [&] (size_t i, const char* title, int x, int width)
    {
        cells[i] = { { x, top, width, getHeight() - top - 8 }, title };
        const float text = st::fonts::stringWidth (titleFont(), title);
        locks[i]->setBounds (x + juce::roundToInt (text) + 5, top - 1, 15, 15);
        return cells[i].area.withTrimmedTop (17);
    };
    auto beside = [&] (st::IconButton& b, size_t i) { b.setBounds (locks[i]->getRight() + 2, top - 1, 15, 15); };
    auto split = [&] (int x) { dividers.push_back ((float) x + 0.5f); };

    int x = edge;
    auto r = place (0, "Input", x, 100);
    inMeter.setBounds (r.getX(), 30, 12, 52);
    input->setBounds (r.getX() + 20, knobTop, 80, knobHeight);
    x += 100 + gap; split (x); x += gap;
    r = place (1, "Voice", x, 84);
    mode.setBounds (r.withY (31).withHeight (48));
    x += 84 + gap; split (x); x += gap;
    r = place (2, "Monitoring", x, (w - middle) / 2 - gap - x);
    monitoring.setBounds (r.withY (31).withHeight (48));
    beside (monitoringForAll, 2);
    split ((w - middle) / 2);
    split ((w + middle) / 2);

    x = (w + middle) / 2 + gap;
    const int outW = 94, limW = 112, keyW = w - edge - x - outW - limW - 4 * gap;
    r = place (3, "Key", x, keyW);
    beside (keyForAll, 3);
    keys.setBounds (x + keyW - 19, top - 5, 24, 24);
    auto row = r.withY (31).withHeight (25);
    ear.setBounds (x + keyW - 40, top - 4, 21, 22);
    scale.setBounds (row.withY (60));
    progress.setBounds (scale.getBounds());
    root.setBounds (row.removeFromLeft (46));
    reference.setBounds (row.withTrimmedLeft (2).withWidth (row.getWidth() + 3));      // room for the text field
    x += keyW + gap; split (x); x += gap;
    r = place (4, "Limiter", x, limW);
    limiterOn.setBounds (x + limW - 30, top - 2, 30, 18);
    ceiling->setBounds (r.getX(), knobTop, 80, knobHeight);
    limitMeter.setBounds (r.getX() + 88, 33, 24, 50);
    x += limW + gap; split (x); x += gap;
    r = place (5, "Output", x, outW);
    output->setBounds (r.getX() - 6, knobTop, 80, knobHeight);
    outMeter.setBounds (r.getRight() - 12, 30, 12, 52);
}

//==============================================================================
void BypassText::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat();
    if (isOn())
    {
        g.setColour (style::controlColour());
        g.fillEllipse (juce::Rectangle<float> (4.8f, 4.8f).withCentre ({ r.getX() + 8.0f, r.getCentreY() + 0.3f }));
    }
    g.setFont (st::fonts::semibold (13.3f));
    g.setColour (isOn() || isMouseOver() ? t.text : t.silkInkQuiet);
    g.drawText ("Bypass", r.withTrimmedLeft (18.4f), juce::Justification::centredLeft, false);
}

StatusBar::StatusBar (StVoxProcessor& p) : proc (p), bypass (p.param (ids::bypass), &p.undoManager, "Bypass")
{
    bypass.setTooltip ("Bypass: click-free, latency compensated");
    addAndMakeVisible (bypass);
    timerCallback();
    startTimerHz (4);
}

void StatusBar::timerCallback()
{
    const juce::String r (proc.isMixing() ? "Mixing" : "Tracking");
    const auto l = juce::String (1000.0 * proc.getLatencySamples() / proc.getSampleRateOrDefault(), 1) + " ms latency";
    const auto b = juce::String (proc.getBpm(), 1) + " BPM";
    if (r == routing && l == latency && b == tempo) return;
    routing = r;
    latency = l;
    tempo = b;
    repaint();
}

void StatusBar::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat();
    style::paintTray (g, r);
    const auto strong = st::fonts::semibold (12.0f), plain = st::fonts::medium (12.0f);
    const float a = st::fonts::stringWidth (strong, routing) + 3.5f, b = st::fonts::stringWidth (plain, latency);
    const float x = r.getCentreX() - 0.5f * (a + b);
    g.setFont (strong);
    g.setColour (t.silkInk);
    g.drawText (routing, juce::Rectangle<float> (x, r.getY(), a, r.getHeight()), juce::Justification::centredLeft, false);
    g.setFont (plain);
    g.setColour (t.textFaint);
    g.drawText (latency, juce::Rectangle<float> (x + a, r.getY(), b + 4.0f, r.getHeight()), juce::Justification::centredLeft, false);
    g.drawText (tempo, r.reduced (22.7f, 0.0f), juce::Justification::centredRight, false);
}

void StatusBar::resized() { bypass.setBounds (getLocalBounds().reduced (18, 0).removeFromLeft (76)); }

//==============================================================================
ScalePopover::ScalePopover (StVoxProcessor& p) : st::Popover ("Scale notes", "click to add or remove"), proc (p), ear (p), progress (p, true)
{
    addAndMakeVisible (progress);
    addChildComponent (ear);
    timerCallback();
    startTimerHz (30);
}

bool ScalePopover::showsAnswers() const { return answers[0].isValid() && ! proc.getKeyFinder().isListening(); }

juce::Rectangle<float> ScalePopover::answer (int i) const
{
    constexpr float gap = 6.0f, listen = 26.0f;
    const float w = (foot.getWidth() - listen - gap * (float) KeyFinder::numAnswers) / (float) KeyFinder::numAnswers;
    return foot.withWidth (w).translated ((float) i * (w + gap), 0.0f);
}

int ScalePopover::answerAt (juce::Point<float> p) const
{
    if (showsAnswers()) for (int i = 0; i < KeyFinder::numAnswers; ++i) if (answers[(size_t) i].isValid() && answer (i).contains (p)) return i;
    return -1;
}

void ScalePopover::timerCallback()
{
    answers = proc.getKeyFinder().getAnswers();
    const bool offer = showsAnswers();
    progress.setVisible (! offer);
    ear.setVisible (offer);
    progress.tick (1.0 / 30.0);
    ear.tick (1.0 / 30.0);
    int now = proc.getScaleMask() + 4096 * (int) proc.getScale() + 65536 * choice (proc, ids::root) + (offer ? 1 << 21 : 0);
    if (offer) for (auto& k : answers) now = now * 31 + k.root + 16 * (int) k.scale;
    if (now != lastMask) { lastMask = now; repaint(); }
}

juce::Rectangle<float> ScalePopover::key (int pc) const
{
    static constexpr int white[] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
    static constexpr bool black[] = { false, true, false, true, false, false, true, false, true, false, true, false };
    const float w = keys.getWidth() / 7.0f;
    const float x = keys.getX() + (float) white[pc] * w;
    if (! black[pc]) return { x + 1.5f, keys.getY(), w - 3.0f, keys.getHeight() };
    return { x + w - 0.32f * w, keys.getY(), 0.64f * w, keys.getHeight() * 0.6f };
}

int ScalePopover::keyAt (juce::Point<float> p) const
{
    for (int pc : { 1, 3, 6, 8, 10, 0, 2, 4, 5, 7, 9, 11 }) if (key (pc).contains (p)) return pc;
    return -1;
}

void ScalePopover::layoutContent (juce::Rectangle<int> r)
{
    auto area = r.toFloat().withTrimmedTop (6.0f);
    foot = area.removeFromBottom (26.0f);
    keys = area.withTrimmedBottom (14.0f);
    progress.setBounds (foot.toNearestInt());
    ear.setBounds (foot.withLeft (foot.getRight() - 26.0f).toNearestInt());
}

void ScalePopover::paintContent (juce::Graphics& g)
{
    // the keys of the pitch display: graphite, the notes of the scale in warm white
    const auto& t = st::Theme::get();
    const auto mask = proc.getScaleMask();
    const int tonic = choice (proc, ids::root);
    const bool hasRoot = proc.getScale() != Scale::chromatic && proc.getScale() != Scale::custom;
    for (int pc : { 0, 2, 4, 5, 7, 9, 11, 1, 3, 6, 8, 10 })
    {
        const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10, in = stvox::contains (mask, pc);
        const auto r = key (pc);
        constexpr float round = 5.5f;
        if (black) { g.setColour (t.silkFace); g.fillRoundedRectangle (r.expanded (2.0f, 0.0f).withBottom (r.getBottom() + 2.0f), round + 1.0f); }
        auto c = in ? style::controlColour().darker (black ? 0.22f : 0.0f) : black ? juce::Colour (0xff232228) : juce::Colour (0xff3b3941);
        if (pc == hover) c = c.interpolatedWith (juce::Colours::white, in ? 0.35f : 0.1f);
        g.setGradientFill (juce::ColourGradient (c.darker (in ? 0.28f : 0.4f), 0.0f, r.getY(), c, 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, round);
        if (! in) { g.setColour (juce::Colours::white.withAlpha (0.08f)); g.drawRoundedRectangle (r.reduced (0.4f), round - 0.4f, 0.8f); }
        g.setColour (in ? t.bg1 : t.textFaint);
        g.setFont (st::fonts::semibold (black ? 10.0f : 11.5f));
        g.drawText (getRootNames()[pc], r.withTop (r.getBottom() - 20.0f), juce::Justification::centred, false);
        if (hasRoot && pc == tonic) g.fillRoundedRectangle (juce::Rectangle<float> (9.0f, 1.6f).withCentre ({ r.getCentreX(), r.getBottom() - 23.0f }), 0.8f);   // the root
    }

    if (! showsAnswers()) return;
    // the likeliest keys; the one in use is lit
    for (int i = 0; i < KeyFinder::numAnswers; ++i)
    {
        const auto& k = answers[(size_t) i];
        if (! k.isValid()) continue;
        const auto r = answer (i);
        const bool used = k.root == tonic && k.scale == proc.getScale(), over = i == hoverAnswer;
        const auto warm = style::controlColour();
        g.setColour (used ? warm.interpolatedWith (juce::Colour (0xff17161a), 0.66f) : juce::Colour (0xff0a090c).withAlpha (0.5f));
        g.fillRoundedRectangle (r, 13.0f);
        g.setColour (used ? warm.withAlpha (0.7f) : juce::Colours::white.withAlpha (over ? 0.24f : 0.13f));
        g.drawRoundedRectangle (r.reduced (0.35f), 12.65f, 0.7f);
        g.setFont (st::fonts::semibold (12.0f));
        g.setColour (used || over ? t.text : t.textDim);
        g.drawFittedText (k.text(), r.reduced (6.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.75f);
    }
}

void ScalePopover::mouseMove (const juce::MouseEvent& e)
{
    const int now = keyAt (e.position), nowAnswer = answerAt (e.position);
    if (now == hover && nowAnswer == hoverAnswer) return;
    hover = now;
    hoverAnswer = nowAnswer;
    setMouseCursor (now < 0 && nowAnswer < 0 ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void ScalePopover::mouseDown (const juce::MouseEvent& e)
{
    if (const int pc = keyAt (e.position); pc >= 0) { toggleScaleNote (proc, pc); repaint(); }
    if (const int i = answerAt (e.position); i >= 0) { proc.applyKey (answers[(size_t) i]); repaint(); }
}

} // namespace stvox
