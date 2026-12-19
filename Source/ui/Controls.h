#pragma once
#include "Common.h"

namespace stvox
{

/** Base of the module controls: the family's gestures (shift = fine, double-click types a value, cmd-click
    (ctrl on Windows) or alt-click resets, wheel nudges, right-click menu) and an optional second parameter that follows along (the other voice of a pair). */
class DragControl : public st::ParameterControl
{
public:
    DragControl (StVoxProcessor&, const juce::String& id, const juce::String& label, const juce::String& tooltip, juce::Colour = style::controlColour());
    ~DragControl() override;

    void setPartner (juce::RangedAudioParameter* partner, bool mirrored);
    /** Replaces the parameter's own value text. */
    std::function<juce::String (float plain)> text;
    void setColour (juce::Colour c) { colour = c; repaint(); }
    void setLabel (const juce::String& l) { label = l; repaint(); }
    bool isDragging() const noexcept { return dragging; }
    /** A value is being typed over this control. */
    bool isTyping() const noexcept { return entry != nullptr; }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

protected:
    juce::String label;
    juce::Colour colour;               // of the fill and the line under it
    bool dragging = false, bipolar = false;
    /** Pixels for the whole range, along x and y (0 = that axis does nothing). */
    virtual juce::Point<float> travel() const = 0;
    virtual juce::Rectangle<int> entryArea() const = 0;
    virtual juce::Justification entryJustification() const { return juce::Justification::centredLeft; }
    juce::String valueText() const;
    /** Position of the value 0 of a bipolar range, 0 otherwise. */
    float origin() const { return bipolar ? param.convertTo0to1 (0.0f) : 0.0f; }

private:
    juce::RangedAudioParameter* partnerParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> partner;
    bool mirrored = false;
    float position = 0.0f;
    juce::Point<float> last;
    std::unique_ptr<juce::TextEditor> entry;
    void begin();
    void set (float normalised);
    void end();
    void showEntry();
};

/** The control of ST Vox: a field of dark glass that fills with its value. The name sits above, the value inside on the
    left with its unit in grey. The filled part is faintly lit, carries three threads and ends in a clear line along the
    bottom; a two-way value fills from the middle and shows a short mark there while it is 0. */
class FillSlider : public DragControl
{
public:
    static constexpr int labelHeight = 14, barHeight = 25, height = labelHeight + barHeight;
    using DragControl::DragControl;
    void paint (juce::Graphics&) override;
    juce::Rectangle<float> bar() const { return getLocalBounds().toFloat().removeFromBottom ((float) barHeight); }

private:
    /** Everything the picture of a field depends on. */
    struct Shown
    {
        juce::String label, value;
        float norm = 0.0f, origin = 0.0f, scale = 0.0f;
        juce::Colour colour;
        juce::Rectangle<int> bounds;
        bool active = false, dragging = false, enabled = false, typing = false, bipolar = false;
        bool operator== (const Shown& o) const
        {
            return juce::exactlyEqual (norm, o.norm) && juce::exactlyEqual (origin, o.origin) && juce::exactlyEqual (scale, o.scale)
                && label == o.label && value == o.value && colour == o.colour && bounds == o.bounds && active == o.active
                && dragging == o.dragging && enabled == o.enabled && typing == o.typing && bipolar == o.bipolar;
        }
    };
    Shown shown;
    juce::Image picture;
    void draw (juce::Graphics&);

    juce::Point<float> travel() const override { return { juce::jmax (60.0f, bar().getWidth()), 170.0f }; }
    juce::Rectangle<int> entryArea() const override { return bar().toNearestInt().reduced (2, 2); }
};

/** A quiet value for what is set once: name on the left, value on the right, no bar. Drags like every other control. */
class InlineValue : public DragControl
{
public:
    static constexpr int height = 20;
    using DragControl::DragControl;
    void paint (juce::Graphics&) override;

private:
    juce::Point<float> travel() const override { return { 170.0f, 170.0f }; }
    juce::Rectangle<int> entryArea() const override { return getLocalBounds().removeFromRight (64); }
    juce::Justification entryJustification() const override { return juce::Justification::centredRight; }
};

/** A value in a rounded bar of its own, name and value inside: for the rows above a display. */
class PillValue : public DragControl
{
public:
    using DragControl::DragControl;
    void paint (juce::Graphics&) override;

private:
    juce::Point<float> travel() const override { return { 170.0f, 170.0f }; }
    juce::Rectangle<int> entryArea() const override { return getLocalBounds().removeFromRight (58).reduced (4, 3); }
    juce::Justification entryJustification() const override { return juce::Justification::centredRight; }
};

//==============================================================================
/** On / off as a small slide: lit in its colour when on, dark when off. An optional name follows on the right. */
class TogglePill : public st::ParameterControl
{
public:
    static constexpr int pillWidth = 27, pillHeight = 15;
    TogglePill (StVoxProcessor&, const juce::String& id, const juce::String& label = {}, const juce::String& tooltip = {});
    void setLabelLeft (bool b) { left = b; repaint(); }
    void setColour (juce::Colour c) { colour = c; repaint(); }
    bool on() const noexcept { return normValue >= 0.5f; }
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override;

    /** The slide on its own, for rows that draw themselves. */
    static void paintPill (juce::Graphics&, juce::Rectangle<float>, bool on, bool over, juce::Colour = style::controlColour());

private:
    juce::String label;
    juce::Colour colour = style::controlColour();
    bool left = false;
};

/** Vertical slide switch with two positions, each with its name beside it. */
class SlideSwitch : public st::ParameterControl
{
public:
    /** top, bottom: the names; topValue: the choice index of the upper position. */
    SlideSwitch (StVoxProcessor&, const juce::String& id, const juce::String& top, const juce::String& bottom, int topValue, const juce::String& tooltip);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::String names[2];
    int topValue;
    bool isTop() const { return juce::roundToInt (param.convertFrom0to1 (normValue)) == topValue; }
};

/** A few choices side by side in one bar, as high as a slider and labelled like one. */
class ChoiceRow : public st::ParameterControl
{
public:
    ChoiceRow (StVoxProcessor&, const juce::String& id, const juce::String& label, juce::StringArray names, const juce::String& tooltip);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void setColour (juce::Colour c) { colour = c; repaint(); }

    /** The bar with its choices on its own, for components that draw themselves. `hover` = -1: none under the mouse. */
    static void paintBar (juce::Graphics&, juce::Rectangle<float>, const juce::StringArray& names, int chosen, int hover, juce::Colour = style::controlColour());

private:
    juce::String label;
    juce::StringArray names;
    juce::Colour colour = style::controlColour();
    int hover = -1;
    juce::Rectangle<float> bar() const { return getLocalBounds().toFloat().removeFromBottom ((float) FillSlider::barHeight); }
    juce::Rectangle<float> cell (int) const;
    int cellAt (juce::Point<float>) const;
    int index() const { return juce::roundToInt (param.convertFrom0to1 (normValue)); }
};

/** Types as drawn symbols side by side; the name of the chosen one belongs into the title next to them. */
class IconTabs : public st::ParameterControl
{
public:
    using Painter = std::function<void (juce::Graphics&, int index, juce::Rectangle<float>, juce::Colour)>;
    IconTabs (StVoxProcessor&, const juce::String& id, juce::StringArray names, juce::Colour, Painter, const juce::String& tooltip);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    juce::StringArray names;
    juce::Colour colour;
    Painter painter;
    int hover = -1;
    juce::Rectangle<float> cell (int) const;
    int cellAt (float x) const { return juce::jlimit (0, names.size() - 1, (int) (x / cell (0).getWidth())); }
    int index() const { return juce::roundToInt (param.convertFrom0to1 (normValue)); }
};

/** A list to choose from, drawn like a slider: name above, value inside on the left, an arrow on the right. The wheel
    steps through the entries. */
class ChoiceBox : public st::ParameterControl
{
public:
    ChoiceBox (StVoxProcessor&, const juce::String& id, const juce::String& label, const juce::String& tooltip);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::String label;
    float wheel = 0.0f;
    int index() const { return juce::roundToInt (param.convertFrom0to1 (normValue)); }
};

} // namespace stvox
