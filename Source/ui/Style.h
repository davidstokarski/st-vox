#pragma once
#include "../Params.h"

namespace stvox::style
{

/** ST Vox's identity: the family's near-black graphite in the silk style and two hues. Warm white (Theme::accent) for
    everything you set and for the voice you hear, purple (liveColour()) for what the plug-in does to the voice.
    Called once from the processor constructor. */
void applyTheme();

/** The window backdrop: graphite, lighter under the header, near-black towards the footer. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> area);

/** The quiet dark strip behind the header. */
void paintHeader (juce::Graphics&, juce::Rectangle<float> area);

/** Footer tray: flat, with a hairline on top. */
void paintTray (juce::Graphics&, juce::Rectangle<float> area);

/** Card of smoked glass with a fine edge. `lit` (0..1) outlines it in `tint` (the open module, a switched on effect). */
void paintCard (juce::Graphics&, juce::Rectangle<float> box, float radius, juce::Colour tint, float lit);

/** Recessed well for pictures, sliders and slots inside a card. */
void paintWell (juce::Graphics&, juce::Rectangle<float> box, float radius = 9.6f);

/** The one label style: small semibold text in sentence case above a control, in a card's corner, in front of a value. */
void paintLabel (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Justification = juce::Justification::centredLeft, bool bright = false);

/** The little open arrow of a menu. */
void paintChevron (juce::Graphics&, juce::Point<float> centre, juce::Colour, float width = 6.9f);

/** The mark under a chosen icon: one line, and one to two shorter, fainter ones below it. `y` is the upper line. */
void paintUnderline (juce::Graphics&, float centreX, float y, float halfWidth, float step, int lines, juce::Colour, float thickness);

/** The dark face of knobs and switch caps, lighter at the top. */
void fillFace (juce::Graphics&, const juce::Path&, juce::Rectangle<float> box, float lift = 0.0f);

/** Everything you set: fills, underlines, switches, knob arcs, curves of a setting. */
juce::Colour controlColour();

/** What the plug-in does to the voice, live: pitch pulled in, level taken away, echoes, reverb. */
juce::Colour liveColour();

/** The main hue of a module's pictures: one of the two above. */
using Module = ModuleId;
juce::Colour moduleColour (Module);
using stvox::moduleName;

/** The lead voice, and what a module takes away. */
juce::Colour leadColour();
juce::Colour reductionColour();

/** The four harmony pairs: shades of the two hues. */
juce::Colour pairColour (int pair);

juce::Colour delayColour();
juce::Colour reverbColour();
juce::Colour modColour();
juce::Colour doublerColour();

} // namespace stvox::style
