#pragma once
#include "Controls.h"

namespace stvox
{

/** The small live picture on a module's card: what the module is doing, readable without opening it. All share one frame
    and one language: warm white for what you set and for the voice, purple for what is done to it.
    Tune: the note and how far it is pulled. Gate: the voice of the last seconds against the opening level. Shape and EQ:
    their curve. De-Esser: bars that light up with the reduction. Compressor: a needle, a row of marks or three bands, by
    type. Saturation: a wave and what becomes of it. Repaints only when its picture changes. */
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
    std::unique_ptr<st::HistoryReader> history;   // gate: its levels
    st::SmoothScroll scroll;
    std::vector<float> shown;                     // what the picture on screen was drawn from

    float life() const { return lit ? 1.0f : 0.35f; }
    /** The values the picture depends on, rounded to what can be seen. */
    std::vector<float> state() const;
    /** Decibels taken away, in the corner. */
    void paintReduction (juce::Graphics&, juce::Rectangle<float>) const;
    void paintTune (juce::Graphics&, juce::Rectangle<float>) const;
    void paintGate (juce::Graphics&, juce::Rectangle<float>) const;
    void paintShape (juce::Graphics&, juce::Rectangle<float>) const;
    void paintEss (juce::Graphics&, juce::Rectangle<float>) const;
    void paintEq (juce::Graphics&, juce::Rectangle<float>) const;
    void paintComp (juce::Graphics&, juce::Rectangle<float>) const;
    void paintSaturation (juce::Graphics&, juce::Rectangle<float>) const;
    /** A response: its line, `threads` lines between it and 0 dB, and a faint fill. */
    void paintCurve (juce::Graphics&, juce::Rectangle<float>, float range, int threads, float fill, const std::function<float (double hz)>& db) const;
};

} // namespace stvox
