#include "Controls.h"

namespace stvox
{

//==============================================================================
DragControl::DragControl (StVoxProcessor& p, const juce::String& id, const juce::String& name, const juce::String& tooltip, juce::Colour c)
    : ParameterControl (p.param (id), &p.undoManager), label (name), colour (c)
{
    const auto range = param.getNormalisableRange();
    bipolar = std::abs (range.start + range.end) < 0.01f;
    setTooltip (tooltip);
    setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
}

DragControl::~DragControl() = default;

void DragControl::setPartner (juce::RangedAudioParameter* other, bool mirror)
{
    if (other == partnerParam && mirror == mirrored) return;
    partnerParam = other;
    mirrored = mirror;
    partner.reset();
    if (other != nullptr) partner = std::make_unique<juce::ParameterAttachment> (*other, [] (float) {}, undo);
}

juce::String DragControl::valueText() const
{
    return text ? text (param.convertFrom0to1 (normValue)) : param.getCurrentValueAsText();
}

void DragControl::begin()
{
    beginEdit();
    if (partner != nullptr) partner->beginGesture();
}

void DragControl::set (float n)
{
    setNormalisedDuringEdit (n);
    if (partner == nullptr) return;
    const float plain = param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, n));
    partner->setValueAsPartOfGesture (mirrored ? -plain : plain);
}

void DragControl::end()
{
    if (partner != nullptr) partner->endGesture();
    endEdit();
}

void DragControl::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    if (e.mods.isAltDown()) { begin(); set (param.getDefaultValue()); end(); return; }
    if (e.mods.isCommandDown()) { showEntry(); return; }
    last = e.position;
    position = normValue;
    dragging = true;
    begin();
    repaint();
}

void DragControl::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const auto range = param.getNormalisableRange();
    auto span = travel();
    if (range.interval >= 0.99f)          // stepped values move at least 9 px per step
    {
        const float least = 9.0f * (range.end - range.start) / range.interval;
        if (span.x > 0.0f) span.x = juce::jmax (span.x, least);
        span.y = juce::jmax (span.y, least);
    }
    const auto d = e.position - last;
    last = e.position;
    const float move = (span.x > 0.0f ? d.x / span.x : 0.0f) - d.y / span.y;
    position = juce::jlimit (0.0f, 1.0f, position + move / (e.mods.isShiftDown() ? 6.0f : 1.0f));
    set (position);
}

void DragControl::mouseUp (const juce::MouseEvent&)
{
    if (! dragging) return;
    dragging = false;
    end();
    repaint();
}

void DragControl::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown() || e.mods.isCommandDown()) return;
    begin();
    set (param.getDefaultValue());
    end();
}

void DragControl::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    // sideways wheel movement belongs to the row of cards
    if (dragging || std::abs (w.deltaX) > std::abs (w.deltaY)) { juce::Component::mouseWheelMove (e, w); return; }
    if (juce::exactlyEqual (w.deltaY, 0.0f)) return;
    const auto range = param.getNormalisableRange();
    float step = w.deltaY * (e.mods.isShiftDown() ? 0.05f : 0.2f) * (w.isReversed ? -1.0f : 1.0f);
    if (range.interval >= 0.99f) step = (step > 0.0f ? 1.0f : -1.0f) * range.interval / (range.end - range.start);
    begin();
    set (normValue + step);
    end();
}

void DragControl::showEntry()
{
    entry = std::make_unique<juce::TextEditor>();
    auto& ed = *entry;
    addAndMakeVisible (ed);
    ed.setBounds (entryArea());
    ed.setJustification (juce::Justification::centredLeft);
    ed.setFont (st::fonts::semibold (12.0f));
    ed.setText (param.getText (normValue, 32), false);
    ed.setSelectAllWhenFocused (true);
    auto finish = [this] (bool apply)
    {
        if (entry == nullptr) return;
        if (apply) { begin(); set (param.getValueForText (entry->getText())); end(); }
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<DragControl> (this)]
        {
            if (safe != nullptr) { safe->entry.reset(); safe->repaint(); }
        });
    };
    ed.onReturnKey = [finish] { finish (true); };
    ed.onEscapeKey = [finish] { finish (false); };
    ed.onFocusLost = [finish] { finish (true); };
    ed.grabKeyboardFocus();
    ed.selectAll();
}

//==============================================================================
namespace
{
    /** Writes a value with its unit in grey: "62 %", "-50.0 dB". Values without a unit stay whole. */
    void paintValue (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just, juce::Colour colour, float height = 12.0f)
    {
        const auto& t = st::Theme::get();
        static const juce::StringArray units { "%", "dB", "Hz", "kHz", "ms", "s", "st", "ct" };
        juce::String number = text, unit;
        const int split = text.length() - text.trimEnd().length() + text.indexOfAnyOf ("%dHkmsc");
        if (split > 0 && units.contains (text.substring (split).trim()) && text.substring (0, split).containsOnly ("+-0123456789. "))
        {
            number = text.substring (0, split).trimEnd();
            unit = text.substring (split).trim();
        }
        const auto big = st::fonts::semibold (height), small = st::fonts::medium (height - 1.5f);
        const float w = st::fonts::stringWidth (big, number), u = unit.isEmpty() ? 0.0f : st::fonts::stringWidth (small, unit) + 3.0f;
        if (w + u > r.getWidth() || unit.isEmpty())
        {
            g.setFont (big);
            g.setColour (colour);
            g.drawFittedText (text, r.toNearestInt(), just, 1, 0.75f);
            return;
        }
        const float x = just.testFlags (juce::Justification::right) ? r.getRight() - w - u : just.testFlags (juce::Justification::horizontallyCentred) ? r.getCentreX() - 0.5f * (w + u) : r.getX();
        g.setFont (big);
        g.setColour (colour);
        g.drawText (number, juce::Rectangle<float> (x, r.getY(), w + 2.0f, r.getHeight()), juce::Justification::centredLeft, false);
        g.setFont (small);
        g.setColour (t.textFaint.interpolatedWith (t.textDim, 0.4f).withMultipliedAlpha (colour.getFloatAlpha()));
        g.drawText (unit, juce::Rectangle<float> (x + w + 3.0f, r.getY() + 0.5f, u + 2.0f, r.getHeight()), juce::Justification::centredLeft, false);
    }

    constexpr float barRadius = 5.0f, barInset = 9.0f;

    /** The well of a bar with its outline under the mouse. */
    void paintBar (juce::Graphics& g, juce::Rectangle<float> r, bool active, bool pressed)
    {
        style::paintWell (g, r, barRadius);
        if (! active) return;
        g.setColour (juce::Colours::white.withAlpha (pressed ? 0.2f : 0.11f));
        g.drawRoundedRectangle (r.reduced (0.5f), barRadius - 0.5f, 1.0f);
    }
}

void FillSlider::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool active = (isMouseOver() || dragging) && isEnabled();
    style::paintLabel (g, label, getLocalBounds().toFloat().withHeight ((float) labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, active);

    const auto r = bar();
    paintBar (g, r, active, dragging);
    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle (r, barRadius);
    g.reduceClipRegion (clip);
    const float from = r.getX() + r.getWidth() * origin(), to = r.getX() + r.getWidth() * normValue;
    const auto fill = juce::Rectangle<float>::leftTopRightBottom (juce::jmin (from, to), r.getY(), juce::jmax (from, to), r.getBottom());
    const auto line = r.withTop (r.getBottom() - 1.5f);
    g.setColour (juce::Colours::white.withAlpha (0.10f));
    g.fillRect (line);
    if (fill.getWidth() > 0.4f)
    {
        g.setColour (colour.withAlpha (active ? 0.17f : 0.115f));
        g.fillRect (fill);
        g.setColour (colour.withAlpha (active ? 1.0f : 0.8f));
        g.fillRect (fill.withTop (line.getY()));
    }
    if (bipolar)
    {
        g.setColour (juce::Colours::white.withAlpha (0.28f));
        g.fillRect (from - 0.5f, r.getBottom() - 5.0f, 1.0f, 5.0f);
    }
    g.restoreState();
    paintValue (g, valueText(), r.withTrimmedLeft (barInset).withTrimmedRight (4.0f), juce::Justification::centredLeft, isEnabled() ? t.text : t.textFaint);
}

//==============================================================================
void InlineValue::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool active = (isMouseOver() || dragging) && isEnabled();
    const auto r = getLocalBounds().toFloat();
    style::paintLabel (g, label, r.withTrimmedLeft (1.0f), juce::Justification::centredLeft, active);
    paintValue (g, valueText(), r.withTrimmedLeft (40.0f).withTrimmedRight (1.0f), juce::Justification::centredRight, isEnabled() ? active ? t.text : t.text.withAlpha (0.82f) : t.textFaint, 11.5f);
    const auto line = juce::Rectangle<float> (r.getX(), r.getBottom() - 1.0f, r.getWidth(), 1.0f);
    g.setColour (juce::Colours::white.withAlpha (active ? 0.16f : 0.07f));
    g.fillRect (line);
    if (! active) return;
    // how far the value is, while it is being looked at
    const float from = r.getWidth() * origin(), to = r.getWidth() * normValue;
    g.setColour (colour.withAlpha (0.8f));
    g.fillRect (line.withX (r.getX() + juce::jmin (from, to)).withWidth (std::abs (to - from)));
}

//==============================================================================
TogglePill::TogglePill (StVoxProcessor& p, const juce::String& id, const juce::String& name, const juce::String& tooltip)
    : ParameterControl (p.param (id), &p.undoManager), label (name)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip (tooltip);
}

void TogglePill::paintPill (juce::Graphics& g, juce::Rectangle<float> pill, bool on, bool over)
{
    const auto& t = st::Theme::get();
    const float round = pill.getHeight() * 0.5f;
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillRoundedRectangle (pill, round);
    g.setColour (on ? style::controlColour().withAlpha (over ? 0.62f : 0.5f) : juce::Colours::white.withAlpha (over ? 0.13f : 0.07f));
    g.fillRoundedRectangle (pill.reduced (1.0f), round - 1.0f);
    const float d = pill.getHeight() - 4.0f;
    const auto cap = juce::Rectangle<float> (d, d).withCentre ({ on ? pill.getRight() - 2.0f - d * 0.5f : pill.getX() + 2.0f + d * 0.5f, pill.getCentreY() });
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillEllipse (cap.translated (0.0f, 0.8f));
    g.setGradientFill (juce::ColourGradient (on ? juce::Colours::white : t.knobDark.brighter (0.25f), 0.0f, cap.getY(), on ? juce::Colour (0xffe2e1e6) : t.knobDark.darker (0.1f), 0.0f, cap.getBottom(), false));
    g.fillEllipse (cap);
}

void TogglePill::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool lit = on(), over = isMouseOver() && isEnabled();
    auto r = getLocalBounds().toFloat();
    const auto size = juce::Rectangle<float> ((float) pillWidth, (float) pillHeight);
    const auto pill = label.isEmpty() ? size.withCentre (r.getCentre()) : size.withCentre ({ left ? r.getRight() - size.getWidth() * 0.5f - 1.0f : r.getX() + size.getWidth() * 0.5f + 1.0f, r.getCentreY() });
    paintPill (g, pill, lit, over);
    if (label.isEmpty()) return;
    g.setFont (st::fonts::semibold (11.5f));
    g.setColour (lit || over ? t.text : t.textDim);
    g.drawText (label, left ? r.withRight (pill.getX() - 7.0f) : r.withLeft (pill.getRight() + 7.0f), left ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
}

void TogglePill::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    setNormalisedAsGesture (on() ? 0.0f : 1.0f);
}

//==============================================================================
SlideSwitch::SlideSwitch (StVoxProcessor& p, const juce::String& id, const juce::String& top, const juce::String& bottom, int topIndex, const juce::String& tooltip)
    : ParameterControl (p.param (id), &p.undoManager), names { top, bottom }, topValue (topIndex)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip (tooltip);
}

void SlideSwitch::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat();
    const auto slot = juce::Rectangle<float> (15.0f, r.getHeight() - 2.0f).withPosition (r.getX() + 1.0f, r.getY() + 1.0f);
    const bool top = isTop(), over = isMouseOver();
    style::paintWell (g, slot, 7.5f);
    const float half = slot.getHeight() * 0.5f;
    const auto cap = juce::Rectangle<float> (11.0f, half - 3.0f).withCentre ({ slot.getCentreX(), top ? slot.getY() + half * 0.5f + 0.5f : slot.getBottom() - half * 0.5f - 0.5f });
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRoundedRectangle (cap.translated (0.0f, 1.2f), 5.5f);
    g.setGradientFill (juce::ColourGradient (t.knobLight.brighter (over ? 0.15f : 0.0f), 0.0f, cap.getY(), t.knobDark.brighter (over ? 0.15f : 0.0f), 0.0f, cap.getBottom(), false));
    g.fillRoundedRectangle (cap, 5.5f);
    for (float y : { -2.0f, 0.5f }) { g.setColour (juce::Colours::black.withAlpha (0.35f)); g.fillRect (cap.getCentreX() - 3.0f, cap.getCentreY() + y, 6.0f, 1.0f); }
    g.setFont (st::fonts::semibold (12.0f));
    for (int i = 0; i < 2; ++i)
    {
        const bool active = (i == 0) == top;
        g.setColour (active ? t.text : over ? t.textDim : t.textFaint);
        g.drawText (names[i], juce::Rectangle<float> (slot.getRight() + 8.0f, r.getY() + (float) i * r.getHeight() * 0.5f, r.getWidth() - slot.getWidth() - 9.0f, r.getHeight() * 0.5f), juce::Justification::centredLeft, false);
    }
}

void SlideSwitch::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    // a click on a name chooses it, a click on the slot flips
    const bool wantTop = e.position.x > 18.0f ? e.position.y < (float) getHeight() * 0.5f : ! isTop();
    if (wantTop != isTop()) setNormalisedAsGesture (param.convertTo0to1 ((float) (wantTop ? topValue : 1 - topValue)));
}

//==============================================================================
ChoiceRow::ChoiceRow (StVoxProcessor& p, const juce::String& id, const juce::String& name, juce::StringArray n, const juce::String& tooltip)
    : ParameterControl (p.param (id), &p.undoManager), label (name), names (std::move (n))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip (tooltip);
}

juce::Rectangle<float> ChoiceRow::cell (int i) const
{
    const auto r = bar();
    const float w = r.getWidth() / (float) names.size();
    return { r.getX() + w * (float) i, r.getY(), w, r.getHeight() };
}

int ChoiceRow::cellAt (juce::Point<float> p) const
{
    for (int i = 0; i < names.size(); ++i) if (cell (i).contains (p)) return i;
    return -1;
}

void ChoiceRow::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    style::paintLabel (g, label, getLocalBounds().toFloat().withHeight ((float) FillSlider::labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, hover >= 0);
    paintBar (g, bar(), hover >= 0, false);
    for (int i = 0; i < names.size(); ++i)
    {
        const bool active = i == index();
        const auto r = cell (i).reduced (2.0f);
        if (active)
        {
            g.setColour (style::controlColour().withAlpha (0.16f));
            g.fillRoundedRectangle (r, 3.5f);
        }
        g.setFont (st::fonts::semibold (11.5f));
        g.setColour (active ? t.text : hover == i ? t.text.withAlpha (0.85f) : t.textFaint.brighter (0.12f));
        g.drawFittedText (names[i], r.toNearestInt(), juce::Justification::centred, 1, 0.8f);
    }
}

void ChoiceRow::mouseMove (const juce::MouseEvent& e) { if (const int n = cellAt (e.position); n != hover) { hover = n; repaint(); } }

void ChoiceRow::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    if (const int n = cellAt (e.position); n >= 0 && n != index()) setNormalisedAsGesture (param.convertTo0to1 ((float) n));
}

//==============================================================================
IconTabs::IconTabs (StVoxProcessor& p, const juce::String& id, juce::StringArray n, juce::Colour c, Painter paintFn, const juce::String& tooltip)
    : ParameterControl (p.param (id), &p.undoManager), names (std::move (n)), colour (c), painter (std::move (paintFn))
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip (tooltip);
}

juce::Rectangle<float> IconTabs::cell (int i) const
{
    const auto r = getLocalBounds().toFloat();
    const float w = r.getWidth() / (float) names.size();
    return { r.getX() + w * (float) i, r.getY(), w, r.getHeight() };
}

void IconTabs::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    for (int i = 0; i < names.size(); ++i)
    {
        const bool active = i == index(), over = i == hover;
        const auto r = cell (i);
        painter (g, i, juce::Rectangle<float> (26.0f, 20.0f).withCentre ({ r.getCentreX(), r.getCentreY() - 2.0f }), active ? t.text : over ? t.textDim : t.textFaint.withAlpha (0.8f));
        if (active)
        {
            g.setColour (colour);
            g.fillRoundedRectangle (juce::Rectangle<float> (16.0f, 2.0f).withCentre ({ r.getCentreX(), r.getBottom() - 1.0f }), 1.0f);
        }
    }
}

void IconTabs::mouseMove (const juce::MouseEvent& e)
{
    const int n = cellAt (e.position.x);
    if (n != hover) { hover = n; repaint(); }
}

void IconTabs::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    if (const int n = cellAt (e.position.x); n != index()) setNormalisedAsGesture (param.convertTo0to1 ((float) n));
}

//==============================================================================
ChoiceBox::ChoiceBox (StVoxProcessor& p, const juce::String& id, const juce::String& name, const juce::String& tooltip)
    : ParameterControl (p.param (id), &p.undoManager), label (name)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip (tooltip);
}

void ChoiceBox::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool active = isMouseOver() && isEnabled();
    style::paintLabel (g, label, getLocalBounds().toFloat().withHeight ((float) FillSlider::labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, active);
    auto r = getLocalBounds().toFloat().removeFromBottom ((float) FillSlider::barHeight);
    paintBar (g, r, active, false);
    st::icons::draw (g, st::icons::Icon::chevronDown, juce::Rectangle<float> (9.0f, 9.0f).withCentre ({ r.getRight() - 12.0f, r.getCentreY() + 0.5f }), active ? t.text : t.textFaint, 2.2f);
    g.setFont (st::fonts::semibold (12.0f));
    g.setColour (isEnabled() ? t.text : t.textFaint);
    g.drawFittedText (param.getCurrentValueAsText(), r.withTrimmedLeft (barInset).withTrimmedRight (20.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.8f);
}

void ChoiceBox::mouseDown (const juce::MouseEvent& e)
{
    if (! isEnabled()) return;
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    juce::PopupMenu menu;
    const auto names = param.getAllValueStrings();
    for (int i = 0; i < names.size(); ++i) menu.addItem (i + 1, names[i], true, i == index());
    st::showMenu (menu, this, [safe = juce::Component::SafePointer<ChoiceBox> (this)] (int r)
    {
        if (r > 0 && safe != nullptr) safe->setNormalisedAsGesture (safe->param.convertTo0to1 ((float) (r - 1)));
    });
}

void ChoiceBox::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (std::abs (w.deltaX) > std::abs (w.deltaY)) { juce::Component::mouseWheelMove (e, w); return; }
    wheel += w.deltaY * (w.isReversed ? 1.0f : -1.0f) * 6.0f;
    if (std::abs (wheel) < 1.0f) return;
    const int to = juce::jlimit (0, param.getNumSteps() - 1, index() + (wheel > 0.0f ? 1 : -1));
    wheel = 0.0f;
    if (to != index()) setNormalisedAsGesture (param.convertTo0to1 ((float) to));
}

} // namespace stvox
