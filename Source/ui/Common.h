#pragma once
#include "../PluginProcessor.h"
#include "Style.h"

namespace stvox
{

/** Plain value of a parameter. */
inline float raw (const StVoxProcessor& p, const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); }
inline bool isOn (const StVoxProcessor& p, const juce::String& id) { return raw (p, id) > 0.5f; }
inline int choice (const StVoxProcessor& p, const juce::String& id) { return juce::roundToInt (raw (p, id)); }

/** Sets parameters to plain values as one named undo step. */
void setParams (StVoxProcessor&, const juce::String& undoName, std::initializer_list<std::pair<juce::String, float>>);

/** What the handles that a display draws itself have in common with a control: a whole gesture to a value (0..1), one undo step that
    is named after the parameter and its new value... */
void setValue (StVoxProcessor&, juce::RangedAudioParameter&, float normalised);
/** ...and typing it in a field over `area`. `name` stands before the value ("Q "). An emptied or untouched field applies nothing. */
juce::TextEditor& typeValue (st::ValueEntry&, juce::Component& over, juce::Rectangle<int> area, juce::RangedAudioParameter&, std::function<void (float normalised)> apply, const juce::String& name = {});

/** Switches a note of the scale on or off. Editing a factory scale turns it into the custom one first. The last note stays. */
void toggleScaleNote (StVoxProcessor&, int pitchClass);

/** The knob of ST Vox: a dark face with a thin open outline and the value as an arc inside it. A two-way value at 0 shows
    one short mark at the top instead. The value itself stands below. */
std::unique_ptr<st::Knob> makeKnob (StVoxProcessor&, const juce::String& id, const juce::String& label, const juce::String& tooltip,
                                    juce::Colour, st::Knob::Size = st::Knob::Size::small, st::Knob::Look = st::Knob::Look::classic);

/** Small power symbol bound to a switch: lit in its colour when on. */
class PowerButton : public st::ParameterControl
{
public:
    PowerButton (StVoxProcessor&, const juce::String& id, juce::Colour);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override;

private:
    juce::Colour colour;
};

/** Padlock in front of a footer setting: closed = presets leave it alone. */
class LockButton : public juce::Component, public juce::SettableTooltipClient
{
public:
    LockButton (StVoxProcessor&, Lock);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override;
    void refresh();

private:
    StVoxProcessor& proc;
    Lock lock;
    bool closed = false;
};

/** Peaks of a level feed with display ballistics: instant attack, smooth release. Returns 0..1 over 60 dB. */
struct Ballistics
{
    float db = -100.0f;
    bool update (float newDb, double dt, float releaseDbPerSecond = 40.0f)
    {
        const float before = db;
        db = juce::jmax (newDb, db - releaseDbPerSecond * (float) dt, -100.0f);
        return std::abs (db - before) > 0.05f;
    }
    float norm (float lo = -60.0f, float hi = 0.0f) const { return juce::jlimit (0.0f, 1.0f, (db - lo) / (hi - lo)); }
};

/** Writes a short text with a dim unit behind it: "-3.2 dB". */
void drawValue (juce::Graphics&, const juce::String& value, const juce::String& unit, juce::Rectangle<float>, float height, juce::Justification, juce::Colour);

inline float smoothstep (float x) { x = juce::jlimit (0.0f, 1.0f, x); return x * x * (3.0f - 2.0f * x); }

} // namespace stvox
