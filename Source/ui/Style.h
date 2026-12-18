#pragma once
#include "../Params.h"

namespace stvox::style
{

/** ST Vox's identity: the shared ST tokens on neutral graphite, so that the only colours on screen are signals, with rose
    for the lead voice. Called once from the processor constructor. */
void applyTheme();

/** The window backdrop: near-black graphite, a faint rose light from below, vignette. */
void paintBackdrop (juce::Graphics&, juce::Rectangle<float> area);

/** Footer tray: dark, rounded top corners and a faded top edge light. */
void paintTray (juce::Graphics&, juce::Rectangle<float> area);

/** Graphite card with a tapered top-edge light. `lit` (0..1) outlines it in `tint` (the open module, a switched on effect). */
void paintCard (juce::Graphics&, juce::Rectangle<float> box, float radius, juce::Colour tint, float lit);

/** Recessed well for pictures, sliders and slots inside a card. */
void paintWell (juce::Graphics&, juce::Rectangle<float> box, float radius = 6.0f);

/** The one label style: small capitals above a control, in a card's corner, in front of a value. */
void paintLabel (juce::Graphics&, const juce::String&, juce::Rectangle<float>, juce::Justification = juce::Justification::centredLeft, bool bright = false);

/** Every control is neutral: light graphite for fills, underlines and switches. Colour belongs to the pictures of the
    sound, so it always means a signal. */
juce::Colour controlColour();

/** The seven correction modules each own a signal colour for their pictures: miniature, curve, live readouts. */
using Module = ModuleId;
juce::Colour moduleColour (Module);
using stvox::moduleName;

/** The lead voice, and what a module takes away. */
juce::Colour leadColour();
juce::Colour reductionColour();

/** The four harmony pairs. */
juce::Colour pairColour (int pair);

juce::Colour delayColour();
juce::Colour reverbColour();
juce::Colour modColour();
juce::Colour doublerColour();

} // namespace stvox::style
