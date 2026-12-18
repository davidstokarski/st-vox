#pragma once
#include "Controls.h"

namespace stvox
{

/** The small live picture on a module's card: what the module is doing, readable without opening it. All share one frame.
    Tune: the note and how far it is moved. Gate: the level around its lamp. Shape and EQ: their curve. De-Esser: a ladder
    of reduction. Compressor: a needle, a row of lights or three bands, by type. Saturation: a wave and what becomes of it. */
class Miniature : public juce::Component
{
public:
    Miniature (StVoxProcessor&, style::Module);
    void tick (double dt, bool lit);
    void paint (juce::Graphics&) override;

private:
    StVoxProcessor& proc;
    const style::Module module;
    const juce::Colour colour;
    bool lit = true;
    double clock = 0.0;
    Ballistics level;
    st::Animated value, presence;                 // what the module does now; is there a voice
    std::array<st::Animated, 3> bands;
    float phase = 0.0f;
    juce::String note;

    float life() const { return lit ? 1.0f : 0.35f; }
    /** Decibels taken away, in the corner. */
    void paintReduction (juce::Graphics&, juce::Rectangle<float>) const;
    void paintTune (juce::Graphics&, juce::Rectangle<float>) const;
    void paintGate (juce::Graphics&, juce::Rectangle<float>) const;
    void paintShape (juce::Graphics&, juce::Rectangle<float>) const;
    void paintEss (juce::Graphics&, juce::Rectangle<float>) const;
    void paintEq (juce::Graphics&, juce::Rectangle<float>) const;
    void paintComp (juce::Graphics&, juce::Rectangle<float>) const;
    void paintSaturation (juce::Graphics&, juce::Rectangle<float>) const;
    void paintCurve (juce::Graphics&, juce::Rectangle<float>, float range, const std::function<float (double hz)>& db) const;
};

} // namespace stvox
