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
    if (e.mods.isAltDown() || e.mods.isCommandDown()) { begin(); set (param.getDefaultValue()); end(); return; }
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
    if (e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;
    showEntry();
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
    ed.setJustification (entryJustification());
    ed.setFont (st::fonts::semibold (12.5f));
    ed.setIndents (6, 0);
    ed.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    ed.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    ed.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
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
    /** A value split into its number and unit: "62 %", "-50.0 dB". Values without a unit stay whole. */
    struct ValueText
    {
        juce::String number, unit;
        explicit ValueText (const juce::String& text) : number (text)
        {
            static const juce::StringArray units { "%", "dB", "Hz", "kHz", "ms", "s", "st", "ct", "oct" };
            const int split = text.length() - text.trimEnd().length() + text.indexOfAnyOf ("%dHkmsco");
            if (split <= 0 || ! units.contains (text.substring (split).trim()) || ! text.substring (0, split).containsOnly ("+-0123456789. ")) return;
            number = text.substring (0, split).trimEnd();
            unit = text.substring (split).trim();
        }
    };

    /** Writes a value with its unit in grey and returns the space it took. */
    juce::Range<float> paintValue (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Justification just, juce::Colour colour, float height = 12.5f)
    {
        const auto& t = st::Theme::get();
        const ValueText v (text);
        const auto big = st::fonts::semibold (height), small = st::fonts::medium (height);
        const float gap = height * 0.23f;
        const float w = st::fonts::stringWidth (big, v.number), u = v.unit.isEmpty() ? 0.0f : st::fonts::stringWidth (small, v.unit) + gap;
        if (w + u > r.getWidth() || v.unit.isEmpty())
        {
            const float used = juce::jmin (r.getWidth(), st::fonts::stringWidth (big, text));
            g.setFont (big);
            g.setColour (colour);
            g.drawFittedText (text, r.toNearestInt(), just, 1, 0.75f);
            const float x = just.testFlags (juce::Justification::right) ? r.getRight() - used : r.getX();
            return { x, x + used };
        }
        const float x = just.testFlags (juce::Justification::right) ? r.getRight() - w - u : r.getX();
        g.setFont (big);
        g.setColour (colour);
        g.drawText (v.number, juce::Rectangle<float> (x, r.getY(), w + 2.0f, r.getHeight()), juce::Justification::centredLeft, false);
        g.setFont (small);
        g.setColour (t.textFaint.withMultipliedAlpha (colour.getFloatAlpha()));
        g.drawText (v.unit, juce::Rectangle<float> (x + w + gap, r.getY(), u + 2.0f, r.getHeight()), juce::Justification::centredLeft, false);
        return { x, x + w + u };
    }

    constexpr float barRadius = 7.6f, barInset = 8.9f;

    /** A field of dark glass. The edge is drawn over whatever lies in it. */
    void paintFieldBack (juce::Graphics& g, juce::Rectangle<float> r, float radius = barRadius)
    {
        g.setColour (juce::Colour (0xff0a090c).withAlpha (0.55f));
        g.fillRoundedRectangle (r, radius);
    }

    void paintFieldEdge (juce::Graphics& g, juce::Rectangle<float> r, bool active, bool pressed, float radius = barRadius)
    {
        g.setColour (juce::Colours::white.withAlpha (pressed ? 0.24f : active ? 0.17f : 0.1f));
        g.drawRoundedRectangle (r.reduced (0.35f), radius - 0.35f, 0.7f);
    }
}

void FillSlider::paint (juce::Graphics& g)
{
    // Dozens of fields are on screen and hardly ever change: each keeps its picture, together with everything that is in it.
    // Only at whole pixel scales, where the picture falls exactly on the pixels; otherwise it would soften the text.
    const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
    if (scale < 1.0f || std::abs (scale - std::round (scale)) > 0.001f) { picture = {}; draw (g); return; }
    Shown now { label, valueText(), normValue, origin(), scale, colour, getLocalBounds(), (isMouseOver() || dragging) && isEnabled(), dragging, isEnabled(), isTyping(), bipolar };
    if (picture.isNull() || ! (now == shown))
    {
        picture = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)), juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), true);
        juce::Graphics into (picture);
        into.addTransform (juce::AffineTransform::scale (scale));
        draw (into);
        shown = now;
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (picture, juce::AffineTransform::scale (1.0f / scale));
}

void FillSlider::draw (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool active = (isMouseOver() || dragging) && isEnabled();
    style::paintLabel (g, label, getLocalBounds().toFloat().withHeight ((float) labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, active);

    const auto r = bar();
    paintFieldBack (g, r);
    const auto inside = r.withTrimmedLeft (barInset).withTrimmedRight (4.0f);
    const ValueText value (valueText());
    const auto font = st::fonts::semibold (12.5f);
    const float textEnd = inside.getX() + juce::jmin (inside.getWidth(), st::fonts::stringWidth (font, value.number + (value.unit.isEmpty() ? "" : " " + value.unit)));

    const float zero = r.getX() + r.getWidth() * origin(), at = r.getX() + r.getWidth() * normValue;
    const auto fill = juce::Rectangle<float>::leftTopRightBottom (juce::jmin (zero, at), r.getY(), juce::jmax (zero, at), r.getBottom());
    constexpr float lineHeight = 1.8f;
    {
        const juce::Graphics::ScopedSaveState clipped (g);
        juce::Path shape;
        shape.addRoundedRectangle (r, barRadius);
        g.reduceClipRegion (shape);
        if (fill.getWidth() > 0.7f)
        {
            g.setColour (colour.withAlpha (active ? 0.17f : 0.13f));
            g.fillRect (fill);
            // three threads; the one at the height of the number only comes up behind it (a stub in front would read as a minus)
            const auto thread = colour.withAlpha (active ? 0.17f : 0.13f);
            g.setColour (thread);
            for (float f : { 0.25f, 0.75f }) g.fillRect (fill.withY (r.getY() + r.getHeight() * f - 0.35f).withHeight (0.7f));
            const float start = juce::jmax (fill.getX(), textEnd + 4.0f);
            if (fill.getRight() - start > 6.0f)
            {
                const auto middle = fill.withLeft (start).withY (r.getCentreY() - 0.35f).withHeight (0.7f);
                if (start > fill.getX()) g.setGradientFill (juce::ColourGradient (thread.withAlpha (0.0f), start, 0.0f, thread, start + 16.0f, 0.0f, false));
                g.fillRect (middle);
            }
            g.setColour (colour);
            g.fillRect (fill.withTop (r.getBottom() - lineHeight));
        }
        else if (bipolar)
        {
            g.setColour (colour);
            g.fillRect (juce::Rectangle<float> (6.9f, lineHeight).withPosition (zero - 3.45f, r.getBottom() - lineHeight));
        }
    }
    if (bipolar && fill.getWidth() > 0.7f)
    {
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.fillRect (zero - 0.5f, r.getBottom() - 5.5f, 1.0f, 3.5f);
    }
    paintFieldEdge (g, r, active, dragging);
    if (! isTyping()) paintValue (g, valueText(), inside, juce::Justification::centredLeft, isEnabled() ? t.text : t.textFaint);
}

//==============================================================================
void InlineValue::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool active = (isMouseOver() || dragging) && isEnabled();
    const auto r = getLocalBounds().toFloat();
    style::paintLabel (g, label, r.withTrimmedLeft (1.0f).withTrimmedBottom (1.0f), juce::Justification::centredLeft, active);
    if (! isTyping())
        paintValue (g, valueText(), r.withTrimmedLeft (40.0f).withTrimmedRight (1.0f).withTrimmedBottom (1.0f), juce::Justification::centredRight, isEnabled() ? t.text : t.textFaint, 12.0f);
    const auto line = juce::Rectangle<float> (r.getX(), r.getBottom() - 1.0f, r.getWidth(), 0.8f);
    g.setColour (juce::Colours::white.withAlpha (active ? 0.17f : 0.1f));
    g.fillRect (line);
    if (! active) return;
    // how far the value is, while it is being looked at
    const float from = r.getWidth() * origin(), to = r.getWidth() * normValue;
    g.setColour (colour);
    g.fillRect (line.withX (r.getX() + juce::jmin (from, to)).withWidth (std::abs (to - from)));
}

void PillValue::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool active = (isMouseOver() || dragging) && isEnabled();
    const auto r = getLocalBounds().toFloat();
    paintFieldBack (g, r, r.getHeight() * 0.5f);
    paintFieldEdge (g, r, active, dragging, r.getHeight() * 0.5f);
    style::paintLabel (g, label, r.withTrimmedLeft (12.0f), juce::Justification::centredLeft, active);
    if (! isTyping())
        paintValue (g, valueText(), r.withTrimmedLeft (40.0f).withTrimmedRight (12.0f), juce::Justification::centredRight, isEnabled() ? t.text : t.textFaint, 12.0f);
}

//==============================================================================
TogglePill::TogglePill (StVoxProcessor& p, const juce::String& id, const juce::String& name, const juce::String& tooltip)
    : ParameterControl (p.param (id), &p.undoManager), label (name)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip (tooltip);
}

void TogglePill::paintPill (juce::Graphics& g, juce::Rectangle<float> area, bool on, bool over, juce::Colour colour)
{
    const auto pill = area.reduced (0.8f, 0.6f);
    const float round = pill.getHeight() * 0.5f, unit = pill.getHeight() / 13.8f;
    if (on) g.setColour (colour.withAlpha (over ? 0.4f : 0.3f));
    else    g.setColour (juce::Colour (0xff0a090c).withAlpha (0.6f));
    g.fillRoundedRectangle (pill, round);
    if (on) g.setColour (colour.interpolatedWith (juce::Colours::white, 0.1f).withAlpha (over ? 1.0f : 0.85f));
    else    g.setColour (juce::Colours::white.withAlpha (over ? 0.28f : 0.16f));
    g.drawRoundedRectangle (pill, round, 0.85f);
    const float inset = 6.9f * unit, d = 8.8f * unit;
    const auto& t = st::Theme::get();
    g.setColour (on ? t.silkMark : juce::Colour (0xff6d6b75).brighter (over ? 0.2f : 0.0f));
    g.fillEllipse (juce::Rectangle<float> (d, d).withCentre ({ on ? pill.getRight() - inset : pill.getX() + inset, pill.getCentreY() }));
}

void TogglePill::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool lit = on(), over = isMouseOver() && isEnabled();
    auto r = getLocalBounds().toFloat();
    const auto size = juce::Rectangle<float> ((float) pillWidth, (float) pillHeight);
    const auto pill = label.isEmpty() ? size.withCentre (r.getCentre()) : size.withCentre ({ left ? r.getRight() - size.getWidth() * 0.5f - 1.0f : r.getX() + size.getWidth() * 0.5f + 1.0f, r.getCentreY() });
    paintPill (g, pill, lit, over, colour);
    if (label.isEmpty()) return;
    g.setFont (st::fonts::semibold (12.0f));
    g.setColour (over ? t.text : t.silkInk);
    g.drawText (label, left ? r.withRight (pill.getX() - 6.5f) : r.withLeft (pill.getRight() + 6.5f), left ? juce::Justification::centredRight : juce::Justification::centredLeft, false);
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
    const auto slot = juce::Rectangle<float> (15.1f, r.getHeight() - 1.2f).withPosition (r.getX() + 1.4f, r.getY() + 0.6f);
    const bool top = isTop(), over = isMouseOver();
    g.setColour (juce::Colour (0xff0a090c).withAlpha (0.6f));
    g.fillRoundedRectangle (slot, 7.55f);
    g.setColour (juce::Colours::white.withAlpha (over ? 0.17f : 0.1f));
    g.drawRoundedRectangle (slot.reduced (0.35f), 7.2f, 0.7f);

    const float half = slot.getHeight() * 0.5f;
    const auto cap = juce::Rectangle<float> (11.0f, half - 3.4f).withCentre ({ slot.getCentreX(), top ? slot.getY() + 2.05f + (half - 3.4f) * 0.5f : slot.getBottom() - 2.05f - (half - 3.4f) * 0.5f });
    const auto ink = style::controlColour().interpolatedWith (juce::Colours::white, 0.25f);
    juce::Path shape;
    shape.addRoundedRectangle (cap, 5.5f);
    style::fillFace (g, shape, cap, over ? 0.06f : 0.0f);
    g.setColour (ink);
    g.strokePath (shape, juce::PathStrokeType (1.05f));
    g.fillRoundedRectangle (juce::Rectangle<float> (5.3f, 1.2f).withCentre (cap.getCentre()), 0.6f);

    g.setFont (st::fonts::semibold (12.8f));
    for (int i = 0; i < 2; ++i)
    {
        const bool active = (i == 0) == top;
        g.setColour (active ? t.text : over ? t.textDim : t.textFaint);
        const float y = i == 0 ? slot.getY() + 12.0f : slot.getBottom() - 12.0f;
        g.drawText (names[i], juce::Rectangle<float> (slot.getRight() + 7.6f, y - 9.0f, r.getRight() - slot.getRight() - 7.6f, 18.0f), juce::Justification::centredLeft, false);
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

void ChoiceRow::paintBar (juce::Graphics& g, juce::Rectangle<float> bar, const juce::StringArray& names, int chosen, int hover, juce::Colour colour)
{
    const auto& t = st::Theme::get();
    const float round = bar.getHeight() * 0.5f, w = bar.getWidth() / (float) juce::jmax (1, names.size());
    paintFieldBack (g, bar, round);
    paintFieldEdge (g, bar, hover >= 0, false, round);
    for (int i = 0; i < names.size(); ++i)
    {
        const auto r = juce::Rectangle<float> (bar.getX() + w * (float) i, bar.getY(), w, bar.getHeight()).reduced (2.75f);
        if (i == chosen)
        {
            g.setColour (colour.interpolatedWith (st::Theme::get().bg1, 0.7f));
            g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
            g.setColour (colour.withAlpha (0.6f));
            g.drawRoundedRectangle (r.reduced (0.35f), r.getHeight() * 0.5f - 0.35f, 0.75f);
        }
        g.setFont (st::fonts::semibold (11.7f));
        g.setColour (i == chosen ? t.text : i == hover ? t.text.withAlpha (0.88f) : t.textDim);
        g.drawFittedText (names[i], r.reduced (3.0f, 0.0f).toNearestInt(), juce::Justification::centred, 1, 0.8f);
    }
}

void ChoiceRow::paint (juce::Graphics& g)
{
    style::paintLabel (g, label, getLocalBounds().toFloat().withHeight ((float) FillSlider::labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, hover >= 0);
    paintBar (g, bar(), names, index(), hover, colour);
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
        painter (g, i, juce::Rectangle<float> (26.0f, 20.0f).withCentre ({ r.getCentreX(), r.getCentreY() - 2.0f }), active ? t.text : over ? t.textDim : juce::Colour (0xff6d6b75));
        if (active) style::paintUnderline (g, r.getCentreX(), r.getBottom() - 3.4f, 9.0f, 3.4f, 2, colour, 1.5f);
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
    const auto r = getLocalBounds().toFloat().removeFromBottom ((float) FillSlider::barHeight);
    paintFieldBack (g, r);
    paintFieldEdge (g, r, active, false);
    style::paintChevron (g, { r.getRight() - 12.4f, r.getCentreY() }, active ? t.text : t.textDim);
    g.setFont (st::fonts::semibold (12.5f));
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
