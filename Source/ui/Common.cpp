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

void setValue (StVoxProcessor& p, juce::RangedAudioParameter& prm, float normalised)
{
    st::WheelTurn::endAny();
    st::ValueEntry::closeAny();
    juce::ParameterAttachment edit (prm, [] (float) {}, &p.undoManager);
    st::gesture::set (prm, edit, &p.undoManager, normalised);
}

juce::TextEditor& typeValue (st::ValueEntry& entry, juce::Component& over, juce::Rectangle<int> area, juce::RangedAudioParameter& prm, std::function<void (float)> apply, const juce::String& name)
{
    const auto& t = st::Theme::get();
    auto& field = entry.open (over, area, name + prm.getText (prm.getValue(), 32), [&prm, name, apply = std::move (apply)] (const juce::String& typed)
    {
        if (const auto v = st::params::readValue (prm, typed.startsWithIgnoreCase (name) ? typed.substring (name.length()) : typed)) apply (*v);
    });
    field.setIndents (4, 0);
    field.setColour (juce::TextEditor::backgroundColourId, t.bg1);
    field.setColour (juce::TextEditor::outlineColourId, style::controlColour().withAlpha (0.5f));
    field.setColour (juce::TextEditor::focusedOutlineColourId, style::controlColour().withAlpha (0.8f));
    over.repaint();
    return field;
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

namespace
{
    /** The shell's knob with its gestures, menu and typing, drawn as a plain face without modulation. */
    struct VoxKnob : st::Knob
    {
        VoxKnob (juce::RangedAudioParameter& p, juce::UndoManager* u, const juce::String& name, juce::Colour c, bool twoWay)
            : st::Knob (p, u, name), ink (c), bipolar (twoWay) {}

        void paint (juce::Graphics& g) override
        {
            const auto& t = st::Theme::get();
            const auto dial = getDialBounds();
            const auto c = dial.getCentre();
            const float r = dial.getWidth() * 0.5f - 4.4f, unit = r / 18.6f;
            const bool hot = isShowingValue() && isEnabled();
            constexpr float end = juce::MathConstants<float>::pi * 140.0f / 180.0f;
            auto arc = [&] (float radius, float a, float b, float width)
            {
                juce::Path p;
                p.addCentredArc (c.x, c.y, radius, radius, 0.0f, juce::jmin (a, b), juce::jmax (a, b), true);
                g.strokePath (p, juce::PathStrokeType (width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };
            const auto box = juce::Rectangle<float> (2.0f * r, 2.0f * r).withCentre (c);
            juce::Path face;
            face.addEllipse (box);
            style::fillFace (g, face, box, hot ? 0.05f : 0.0f);
            g.setColour (t.silkOutline.brighter (hot ? 0.25f : 0.0f));
            arc (r, -end, end, 1.0f);

            g.setColour (isEnabled() ? ink : t.textFaint);
            const float angle = end * (2.0f * normValue - 1.0f), from = bipolar ? 0.0f : -end, at = r - 3.8f * unit;
            if (bipolar && std::abs (normValue - param.convertTo0to1 (0.0f)) < 0.004f)
                g.fillRoundedRectangle (juce::Rectangle<float> (1.9f, 6.0f * unit).withCentre ({ c.x, c.y - r + 4.8f * unit }), 0.95f);
            else if (! bipolar && normValue < 0.005f) g.fillEllipse (juce::Rectangle<float> (2.8f, 2.8f).withCentre (c.getPointOnCircumference (at, -end)));
            else arc (at, from, angle, 2.2f);

            if (getNumChildComponents() > 0) return;          // a value is being typed
            const auto caption = getLocalBounds().toFloat().withTop (dial.getBottom());
            g.setFont (st::fonts::semibold (12.0f));
            g.setColour (isEnabled() ? t.text : t.textFaint);
            g.drawText (param.getCurrentValueAsText(), caption, juce::Justification::centred, false);
        }

        juce::Colour ink;
        bool bipolar;
    };
}

std::unique_ptr<st::Knob> makeKnob (StVoxProcessor& p, const juce::String& id, const juce::String& label, const juce::String& tooltip,
                                    juce::Colour colour, st::Knob::Size size, st::Knob::Look look)
{
    const auto range = p.param (id).getNormalisableRange();
    const bool twoWay = std::abs (range.start + range.end) < 0.01f;
    auto k = std::make_unique<VoxKnob> (p.param (id), &p.undoManager, label, colour, twoWay);
    k->setSize (size);
    k->setLook (look);
    k->setColour (colour);
    k->setTooltip (tooltip);
    k->setBipolar (twoWay);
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
    const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (14.0f, 14.0f);
    st::icons::draw (g, st::icons::Icon::power, r, on ? colour.interpolatedWith (juce::Colours::white, hover ? 0.5f : 0.0f) : (hover ? t.text : t.textFaint), 1.6f);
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
