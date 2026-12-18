#include "Common.h"

namespace stvox
{

void setParams (StVoxProcessor& p, const juce::String& undoName, std::initializer_list<std::pair<juce::String, float>> values)
{
    p.undoManager.beginNewTransaction (undoName);
    for (auto& [id, v] : values)
    {
        auto& prm = p.param (id);
        prm.beginChangeGesture();
        prm.setValueNotifyingHost (prm.convertTo0to1 (v));
        prm.endChangeGesture();
    }
}

void toggleScaleNote (StVoxProcessor& p, int pitchClass)
{
    pitchClass = ((pitchClass % 12) + 12) % 12;
    const auto mask = p.getScaleMask();
    const auto wanted = (ScaleMask) (mask ^ (1 << pitchClass));
    if (countNotes (wanted) == 0) return;

    p.undoManager.beginNewTransaction ("Scale note " + getRootNames()[pitchClass]);
    auto set = [&p] (const juce::String& id, float v)
    {
        auto& prm = p.param (id);
        if (juce::exactlyEqual (prm.convertFrom0to1 (prm.getValue()), v)) return;
        prm.beginChangeGesture();
        prm.setValueNotifyingHost (prm.convertTo0to1 (v));
        prm.endChangeGesture();
    };
    for (int i = 0; i < 12; ++i) set (ids::customNote (i), (wanted >> i) & 1 ? 1.0f : 0.0f);
    set (ids::scale, (float) (int) Scale::custom);
}

std::unique_ptr<st::Knob> makeKnob (StVoxProcessor& p, const juce::String& id, const juce::String& label, const juce::String& tooltip,
                                    juce::Colour colour, st::Knob::Size size, st::Knob::Look look)
{
    auto k = std::make_unique<st::Knob> (p.param (id), &p.undoManager, label);
    k->setSize (size);
    k->setLook (look);
    k->setColour (colour);
    k->setTooltip (tooltip);
    const auto range = p.param (id).getNormalisableRange();
    if (std::abs (range.start + range.end) < 0.01f) k->setBipolar (true);
    return k;
}

//==============================================================================
PowerButton::PowerButton (StVoxProcessor& p, const juce::String& id, juce::Colour c) : ParameterControl (p.param (id), &p.undoManager), colour (c)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Switches this on or off");
}

void PowerButton::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool on = normValue >= 0.5f, hover = isMouseOver();
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (15.0f, 15.0f);
    if (on)
    {
        const auto c = r.getCentre();
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.28f), c.x, c.y, colour.withAlpha (0.0f), c.x + 11.0f, c.y, true));
        g.fillEllipse (r.expanded (4.0f));
    }
    st::icons::draw (g, st::icons::Icon::power, r, on ? colour : (hover ? t.textDim : t.textFaint), 1.9f);
}

void PowerButton::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    setNormalisedAsGesture (normValue >= 0.5f ? 0.0f : 1.0f);
}

//==============================================================================
LockButton::LockButton (StVoxProcessor& p, Lock l) : proc (p), lock (l)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    closed = proc.isLocked (lock);
    refresh();
}

void LockButton::refresh()
{
    const bool now = proc.isLocked (lock);
    if (now == closed && getTooltip().isNotEmpty()) return;
    closed = now;
    const juce::String name (lockName (lock));
    setTooltip (closed ? name + " is locked: loading a preset leaves it as it is. Click to unlock." : name + " changes with presets. Click to lock it.");
    repaint();
}

void LockButton::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto colour = closed ? t.textDim.withAlpha (isMouseOver() ? 1.0f : 0.75f) : t.textFaint.withAlpha (isMouseOver() ? 0.9f : 0.35f);
    st::icons::draw (g, closed ? st::icons::Icon::lock : st::icons::Icon::unlock, getLocalBounds().toFloat().withSizeKeepingCentre (11.5f, 11.5f), colour, 1.8f);
}

void LockButton::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    proc.setLocked (lock, ! proc.isLocked (lock));
    refresh();
}

//==============================================================================
void drawValue (juce::Graphics& g, const juce::String& value, const juce::String& unit, juce::Rectangle<float> r, float height, juce::Justification just, juce::Colour c)
{
    const auto font = st::fonts::semibold (height);
    const auto small = st::fonts::medium (juce::jmax (10.0f, height * 0.62f));
    const float w = st::fonts::stringWidth (font, value), u = unit.isEmpty() ? 0.0f : st::fonts::stringWidth (small, unit) + height * 0.2f;
    const float x = just.testFlags (juce::Justification::right) ? r.getRight() - w - u : just.testFlags (juce::Justification::left) ? r.getX() : r.getCentreX() - 0.5f * (w + u);
    const float base = r.getCentreY() + height * 0.35f;
    g.setColour (c);
    g.setFont (font);
    g.drawSingleLineText (value, juce::roundToInt (x), juce::roundToInt (base));
    if (unit.isEmpty()) return;
    g.setColour (c.withMultipliedAlpha (0.55f));
    g.setFont (small);
    g.drawSingleLineText (unit, juce::roundToInt (x + w + height * 0.2f), juce::roundToInt (base));
}

} // namespace stvox
