#include "Utility.h"

namespace stvox
{

//==============================================================================
namespace
{
    const char* const kSections[] = { "Correction", "Harmonies", "Effects" };

    /** Correction: a wandering pitch that snaps onto steps. Harmonies: a chord on its stem. Effects: a source and its echoes. */
    void drawSection (juce::Graphics& g, int which, juce::Point<float> c, juce::Colour colour)
    {
        const juce::PathStrokeType stroke (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
        juce::Path p;
        g.setColour (colour);
        if (which == 0)
        {
            p.startNewSubPath (c.x - 15.0f, c.y + 5.0f);
            p.cubicTo (c.x - 12.0f, c.y - 7.0f, c.x - 8.5f, c.y - 5.0f, c.x - 7.0f, c.y + 2.0f);
            p.cubicTo (c.x - 5.5f, c.y + 8.5f, c.x - 2.5f, c.y + 8.0f, c.x - 1.0f, c.y + 4.0f);
            g.setColour (colour.withMultipliedAlpha (0.6f));
            g.strokePath (p, stroke);
            g.setColour (colour);
            for (int i = 0; i < 3; ++i)
            {
                const float y = c.y + 4.0f - 6.0f * (float) i, x = c.x + 1.5f + 5.0f * (float) i;
                g.drawLine ({ x, y, x + 5.0f, y }, 2.8f);
            }
            return;
        }
        if (which == 1)
        {
            for (int i = 0; i < 3; ++i)
            {
                juce::Path head;
                head.addEllipse (-5.6f, -3.6f, 11.2f, 7.2f);
                g.fillPath (head, juce::AffineTransform::rotation (-0.35f).translated (c.x - 3.0f, c.y + 8.0f - 7.6f * (float) i));
            }
            p.startNewSubPath (c.x + 2.6f, c.y + 6.0f);
            p.lineTo (c.x + 2.6f, c.y - 14.0f);
            p.quadraticTo (c.x + 10.0f, c.y - 10.5f, c.x + 8.4f, c.y - 3.5f);
            g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            return;
        }
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ c.x - 10.0f, c.y }));
        for (int i = 1; i <= 3; ++i)
        {
            juce::Path arc;
            const float r = 7.2f * (float) i;
            arc.addCentredArc (c.x - 10.0f, c.y, r, r, 0.0f, 0.95f, juce::MathConstants<float>::pi - 0.95f, true);
            g.setColour (colour.withMultipliedAlpha (1.1f - 0.27f * (float) i));
            g.strokePath (arc, stroke);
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
    const juce::Point<float> dot (tab (0).getCentreX() + light.current * tab (0).getWidth(), (float) getHeight() - 14.0f);
    g.setGradientFill (juce::ColourGradient (t.accent.withAlpha (0.35f), dot.x, dot.y, t.accent.withAlpha (0.0f), dot.x + 12.0f, dot.y, true));
    g.fillEllipse (juce::Rectangle<float> (24.0f, 24.0f).withCentre (dot));
    g.setColour (t.accent);
    g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre (dot));
    g.setFont (st::fonts::make (9.6f, st::fonts::Weight::semibold, 0.07f));
    for (int i = 0; i < 3; ++i)
    {
        const bool on = isOn (proc, switchId (i)), sel = (int) selected == i;
        const auto c = (sel ? t.text : hover == i ? t.text.withAlpha (0.85f) : t.textFaint).withMultipliedAlpha (on ? 1.0f : 0.5f);
        drawSection (g, i, { tab (i).getCentreX(), 32.0f }, c);
        g.setColour (c);
        g.drawText (juce::String (kSections[i]).toUpperCase(), tab (i).withTop (55.0f).withHeight (14.0f), juce::Justification::centred, false);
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
void UprightMeter::update (float left, float right, double dt)
{
    bool moved = false;
    if (kind == Kind::level)
    {
        const bool l = a.update (left, dt), r = b.update (right, dt);
        moved = l || r;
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
        constexpr float gap = 2.0f;
        const float w = (r.getWidth() - gap) * 0.5f;
        for (int i = 0; i < 2; ++i)
        {
            const auto& m = i == 0 ? a : b;
            const auto bar = juce::Rectangle<float> (r.getX() + (float) i * (w + gap), r.getY(), w, r.getHeight());
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRoundedRectangle (bar, 1.5f);
            const float n = m.norm (-54.0f, 0.0f);
            if (n < 0.01f) continue;
            juce::ColourGradient c (t.text.withAlpha (0.95f), 0.0f, bar.getY(), t.textFaint.withAlpha (0.7f), 0.0f, bar.getBottom(), false);
            c.addColour (0.12, t.text.withAlpha (0.9f));
            g.setGradientFill (c);
            g.fillRoundedRectangle (bar.withTop (bar.getBottom() - bar.getHeight() * n), 1.5f);
            if (m.db > -0.1f) { g.setColour (t.danger); g.fillRoundedRectangle (bar.withHeight (4.0f), 1.5f); }
        }
        return;
    }
    const auto bar = r.removeFromLeft (6.0f);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRoundedRectangle (bar, 1.5f);
    const float n = juce::jlimit (0.0f, 1.0f, -reduction / 12.0f);
    if (n > 0.005f)
    {
        g.setColour (style::reductionColour());
        g.fillRoundedRectangle (bar.withHeight (juce::jmax (2.0f, bar.getHeight() * n)), 1.5f);
    }
    g.setFont (st::fonts::medium (9.0f));
    g.setColour (t.textFaint);
    for (int db : { 0, 3, 6, 12 })
    {
        const float y = bar.getY() + bar.getHeight() * (float) db / 12.0f;
        g.drawText (juce::String (db), juce::Rectangle<float> (14.0f, 10.0f).withCentre ({ r.getX() + 10.0f, juce::jlimit (bar.getY() + 4.0f, bar.getBottom() - 4.0f, y) }), juce::Justification::centredLeft, false);
    }
}

//==============================================================================
namespace
{
    std::unique_ptr<st::Knob> valueKnob (StVoxProcessor& p, const juce::String& id, const char* label, const char* tip)
    {
        auto k = makeKnob (p, id, label, tip, st::Theme::get().accent);
        k->setShowValueAlways (true);
        return k;
    }
}

UtilityBar::UtilityBar (StVoxProcessor& p)
    : tabs (p), proc (p),
      input (valueKnob (p, ids::inputGain, "Input", "Input gain. Aim for peaks around -12 dB on the meter beside it.")),
      ceiling (valueKnob (p, ids::limiter, "Limiter", "Ceiling of the limiter")),
      output (valueKnob (p, ids::outputGain, "Output", "Output gain, after the limiter")),
      mode (p, ids::inputMode, "Stereo", "Mono", 1, "Mono: one voice (both inputs are summed). Stereo: for doubles, groups and finished stems; a stereo voice is tuned as one and keeps its image."),
      monitoring (p, ids::monitoring, "Mixing", "Tracking", 1, "Tracking: lowest latency, to sing through it. Mixing: best quality with latency compensation (Shape's Dynamics and harmony formants need it)."),
      reference (p.param (ids::refPitch), &p.undoManager), root (p.param (ids::root), &p.undoManager), scale (p.param (ids::scale), &p.undoManager),
      limiterOn (p, ids::limiterOn, {}, "Limiter: the last step, peaks never pass its ceiling")
{
    reference.setFlatStyle (true);
    reference.setTooltip ("Reference pitch: the tuning of the A above middle C");
    root.setTooltip ("Root of the song's key");
    scale.setTooltip ("Scale of the song: Tune and the harmonies follow it");
    keys.setMinimal (true);
    keys.onClick = [this] { if (onEditScale) onEditScale(); };
    for (juce::Component* c : { (juce::Component*) &tabs, (juce::Component*) input.get(), (juce::Component*) ceiling.get(), (juce::Component*) output.get(), (juce::Component*) &inMeter,
                                (juce::Component*) &outMeter, (juce::Component*) &limitMeter, (juce::Component*) &mode, (juce::Component*) &monitoring, (juce::Component*) &reference,
                                (juce::Component*) &root, (juce::Component*) &scale, (juce::Component*) &keys, (juce::Component*) &limiterOn })
        addAndMakeVisible (c);
    static constexpr Lock order[] = { Lock::input, Lock::inputMode, Lock::monitoring, Lock::key, Lock::limiter, Lock::output };
    for (size_t i = 0; i < locks.size(); ++i)
    {
        locks[i] = std::make_unique<LockButton> (p, order[i]);
        addChildComponent (*locks[i]);
    }
    for (auto* b : { &monitoringForAll, &keyForAll }) { b->setMinimal (true); addChildComponent (b); }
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
    const auto a = proc.inputMeter.read(), b = proc.outputMeter.read();
    auto db = [] (float v) { return juce::Decibels::gainToDecibels (v, -100.0f); };
    inMeter.update (db (a.peak[0]), db (proc.isStereoMode() ? a.peak[1] : a.peak[0]), dt);
    outMeter.update (db (b.peak[0]), db (b.peak[1]), dt);
    limitMeter.update (proc.getEngine().limiter.meterReductionDb.load(), 0.0f, dt);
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

void UtilityBar::paint (juce::Graphics& g)
{
    for (const auto& c : cells)
        style::paintLabel (g, c.title, c.area.toFloat().withHeight (14.0f));
    for (float x : dividers)
        st::paint::fadedLine (g, { x, 12.0f }, { x, (float) getHeight() - 12.0f }, juce::Colours::white.withAlpha (0.11f), 1.0f, 0.4f);
    const float y = (float) getHeight() - 0.5f;
    st::paint::fadedLine (g, { 10.0f, y }, { (float) getWidth() - 10.0f, y }, juce::Colours::white.withAlpha (0.10f), 1.0f, 0.25f);
}

void UtilityBar::resized()
{
    dividers.clear();
    const int top = 10, w = getWidth(), edge = 18, gap = 13;                // gap: on both sides of a divider
    // left and right of the sections mirror each other in width
    const int middle = SectionTabs::cellWidth * 3 + 12;
    tabs.setBounds ((w - middle) / 2, 0, middle, getHeight());
    auto place = [&] (size_t i, const char* title, int x, int width)
    {
        cells[i] = { { x, top, width, getHeight() - top - 8 }, title };
        const float text = st::fonts::stringWidth (st::fonts::make (9.2f, st::fonts::Weight::semibold, 0.07f), juce::String (title).toUpperCase());
        locks[i]->setBounds (x + juce::roundToInt (text) + 5, top - 1, 15, 15);
        return cells[i].area.withTrimmedTop (17);
    };
    auto beside = [&] (st::IconButton& b, size_t i) { b.setBounds (locks[i]->getRight() + 2, top - 1, 15, 15); };
    auto split = [&] (int x) { dividers.push_back ((float) x + 0.5f); };

    int x = edge;
    auto r = place (0, "Input", x, 100);
    inMeter.setBounds (r.getX(), r.getY() + 5, 12, r.getHeight() - 9);
    input->setBounds (r.withTrimmedLeft (20).withWidth (80));
    x += 100 + gap; split (x); x += gap;
    r = place (1, "Voice", x, 84);
    mode.setBounds (r.withTrimmedTop (5).withHeight (46));
    x += 84 + gap; split (x); x += gap;
    r = place (2, "Monitoring", x, (w - middle) / 2 - gap - x);
    monitoring.setBounds (r.withTrimmedTop (5).withHeight (46));
    beside (monitoringForAll, 2);
    split ((w - middle) / 2);
    split ((w + middle) / 2);

    x = (w + middle) / 2 + gap;
    const int outW = 94, limW = 112, keyW = w - edge - x - outW - limW - 4 * gap;
    r = place (3, "Key", x, keyW);
    beside (keyForAll, 3);
    keys.setBounds (x + keyW - 18, top - 3, 20, 20);
    auto row = r.withTrimmedTop (4).withHeight (25);
    scale.setBounds (row.translated (0, 29));
    root.setBounds (row.removeFromLeft (46));
    reference.setBounds (row.withTrimmedLeft (4));
    x += keyW + gap; split (x); x += gap;
    r = place (4, "Limiter", x, limW);
    limiterOn.setBounds (x + limW - 30, top - 2, 30, 18);
    ceiling->setBounds (r.withWidth (80));
    limitMeter.setBounds (r.getX() + 86, r.getY() + 5, 26, r.getHeight() - 9);
    x += limW + gap; split (x); x += gap;
    r = place (5, "Output", x, outW);
    output->setBounds (r.withWidth (80).translated (-6, 0));
    outMeter.setBounds (r.getRight() - 12, r.getY() + 5, 12, r.getHeight() - 9);
}

//==============================================================================
StatusBar::StatusBar (StVoxProcessor& p) : proc (p), bypass (p.param (ids::bypass), &p.undoManager, "Bypass", st::Theme::get().danger)
{
    bypass.setFlatStyle (true);
    bypass.setTooltip ("Bypass: click-free, latency compensated");
    addAndMakeVisible (bypass);
    timerCallback();
    startTimerHz (4);
}

void StatusBar::timerCallback()
{
    const double ms = 1000.0 * proc.getLatencySamples() / proc.getSampleRateOrDefault();
    const auto l = juce::String (proc.isMixing() ? "Mixing" : "Tracking") + "  " + juce::String (ms, 1) + " ms latency";
    const auto r = juce::String (proc.getBpm(), 1) + " BPM";
    if (l == left && r == right) return;
    left = l;
    right = r;
    repaint();
}

void StatusBar::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    style::paintTray (g, r);
    g.setFont (st::fonts::medium (12.0f));
    g.setColour (st::Theme::get().textDim);
    g.drawText (left, r.reduced (22.0f, 0.0f), juce::Justification::centred, false);
    g.drawText (right, r.reduced (22.0f, 0.0f), juce::Justification::centredRight, false);
}

void StatusBar::resized() { bypass.setBounds (getLocalBounds().reduced (18, 0).removeFromLeft (76)); }

//==============================================================================
ScalePopover::ScalePopover (StVoxProcessor& p) : st::Popover ("Scale notes", "click to add or remove"), proc (p) { startTimerHz (10); }

void ScalePopover::timerCallback()
{
    const int now = proc.getScaleMask() + 4096 * (int) proc.getScale();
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

void ScalePopover::layoutContent (juce::Rectangle<int> r) { keys = r.toFloat().withTrimmedTop (6.0f); }

void ScalePopover::paintContent (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto accent = style::moduleColour (style::Module::tune);
    const auto mask = proc.getScaleMask();
    const int tonic = choice (proc, ids::root);
    const bool hasRoot = proc.getScale() != Scale::chromatic && proc.getScale() != Scale::custom;
    for (int pc : { 0, 2, 4, 5, 7, 9, 11, 1, 3, 6, 8, 10 })
    {
        const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10, in = stvox::contains (mask, pc);
        const auto r = key (pc);
        if (black) { g.setColour (t.bg1); g.fillRoundedRectangle (r.expanded (2.0f, 0.0f).withBottom (r.getBottom() + 2.0f), 5.0f); }
        auto c = black ? juce::Colour (0xff38383d) : juce::Colour (0xff8c8c92);
        if (in) c = c.interpolatedWith (accent, black ? 0.62f : 0.72f); else c = c.withMultipliedAlpha (0.42f);
        if (pc == hover) c = c.brighter (0.2f);
        g.setGradientFill (juce::ColourGradient (c.darker (0.25f), 0.0f, r.getY(), c, 0.0f, r.getBottom(), false));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (in ? juce::Colour (0xff151517) : t.textDim.withAlpha (0.7f));
        g.setFont (st::fonts::semibold (black ? 9.5f : 11.0f));
        g.drawText (getRootNames()[pc], r.withTop (r.getBottom() - 20.0f), juce::Justification::centred, false);
        if (hasRoot && pc == tonic) g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ r.getCentreX(), r.getBottom() - 26.0f }));
    }
}

void ScalePopover::mouseMove (const juce::MouseEvent& e)
{
    const int now = keyAt (e.position);
    if (now == hover) return;
    hover = now;
    setMouseCursor (now < 0 ? juce::MouseCursor::NormalCursor : juce::MouseCursor::PointingHandCursor);
    repaint();
}

void ScalePopover::mouseDown (const juce::MouseEvent& e)
{
    if (const int pc = keyAt (e.position); pc >= 0) { toggleScaleNote (proc, pc); repaint(); }
}

} // namespace stvox
