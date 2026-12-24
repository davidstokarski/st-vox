#pragma once
#include "Pitch.h"
#include "../Scales.h"

namespace stvox
{

/** Which note of the scale is meant?

    The nearest one is a poor answer: a glide would step on every note in between, a vibrato near the border of two notes
    would flip between them. Instead every note collects how far the voice has been from it (squared, over time), and
    changing the note has a price: the cheapest sequence of notes wins (Viterbi). A step is taken once the voice has
    really moved, a leap sooner than a small step. What the tracker already knows beyond the moment is counted as well,
    so in Mixing the change comes when the voice moves and not after it.

    A singer who holds a pitch halfway between two notes makes both ways cost the same, and the better one would change with
    every tremble. So a note that has been given out stays until another one is better by a margin. */
class NoteChooser
{
public:
    void reset() noexcept;
    /** The note at a mark, `seconds` after the last call; marks must come in order. Without a tracker there is no looking ahead. */
    int choose (const Mark&, double seconds, ScaleMask, const PitchTracker*, double sampleRate) noexcept;
    /** No voice for so long. A short gap is part of the melody, after a long one everything is open again. */
    void rest (double seconds) noexcept { gap += seconds; }
    /** How surely the voice swings around its note, 0..1. */
    float getVibrato() const noexcept { return vibrato; }

private:
    static constexpr int kNotes = 128;
    struct State { std::array<float, kNotes> cost {}; std::array<int16_t, kNotes> origin {}; int best = -1; };
    /** The cheapest way on from here as far as the tracker knows it, from every note or from `only` one. */
    struct Way { float cost = 0.0f; int from = -1; };
    Way lookAhead (const Mark&, float price, ScaleMask, const PitchTracker*, double sampleRate, int only) const noexcept;
    float meant (float note) const noexcept;
    static float step (State&, float note, float seconds, float price, ScaleMask) noexcept;
    void watchVibrato (float note, double seconds) noexcept;

    State state;
    ScaleMask lastMask = 0;
    bool fresh = true;
    double gap = 0.0;
    int said = -1;                      // the note given out
    // vibrato: turning points that follow each other at its pace
    float calm = 0.0f, extreme = 0.0f, lastExtreme = 0.0f, swingFrom = 0.0f, swingTo = 0.0f, vibrato = 0.0f;
    int direction = 0, swings = 0;
    double sinceExtreme = 0.0, swing = 0.0;
};

} // namespace stvox
