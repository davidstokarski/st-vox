#pragma once
#include <juce_core/juce_core.h>
#include <functional>

/** The displays' pictures against the plain way to write them. */
void testRaster (const std::function<void (bool, const juce::String&)>& check);
/** The window as the system shows it, with only those parts drawn again that asked for it, against all of it drawn anew; and
    that nothing is drawn in silence. */
void testWindow (const std::function<void (bool, const juce::String&)>& check);
/** What the parts of a picture cost. */
void printRasterCost();
