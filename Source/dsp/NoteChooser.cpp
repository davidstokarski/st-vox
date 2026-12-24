#include "NoteChooser.h"

namespace stvox
{

namespace
{
    // squared semitones times seconds: a semitone away for 22 ms pays for a change, and after 12 ms more it is made
    constexpr float kPrice = 0.022f;
    constexpr float kMargin = 0.012f;           // so much better another note must be than the one given out
    constexpr float kVibratoPrice = 0.05f;      // on top of it in the middle of a vibrato
}

void NoteChooser::reset() noexcept
{
    state = {};
    fresh = true;
    gap = 0.0;
    said = -1;
    extreme = lastExtreme = vibrato = 0.0f;
    direction = swings = 0;
    sinceExtreme = swing = 0.0;
}

/** Returns what the cheapest path had paid before: the costs are kept relative to it. */
float NoteChooser::step (State& s, float note, float seconds, float price, ScaleMask mask) noexcept
{
    // only the notes around the voice: the others keep more than any path would pay
    const int from = juce::jlimit (0, kNotes - 1, (int) note - 14), to = juce::jlimit (0, kNotes - 1, (int) note + 15);
    float cheapest = 1.0e9f;
    int best = -1;
    for (int n = 0; n < kNotes; ++n)
        if (contains (mask, n) && s.cost[(size_t) n] < cheapest) { cheapest = s.cost[(size_t) n]; best = n; }
    if (best < 0) return 0.0f;
    const float change = cheapest + price;
    const auto origin = s.origin[(size_t) best];
    float least = 1.0e9f;
    int next = best;
    for (int n = 0; n < kNotes; ++n)
    {
        auto& c = s.cost[(size_t) n];
        if (c > change) { c = change; s.origin[(size_t) n] = origin; }
        c -= cheapest;
        if (n < from || n > to) { c = juce::jmax (c, price); continue; }
        const float d = note - (float) n;
        c += d * d * seconds;
        if (contains (mask, n) && c < least) { least = c; next = n; }
    }
    s.best = next;
    return cheapest;
}

/** A vibrato counts as the note it swings around, unless the voice leaves it. */
float NoteChooser::meant (float note) const noexcept
{
    const float middle = 0.5f * (swingFrom + swingTo), reach = 0.5f * std::abs (swingFrom - swingTo) + 0.3f;
    return std::abs (note - middle) < reach ? note + vibrato * (middle - note) : note;
}

NoteChooser::Way NoteChooser::lookAhead (const Mark& m, float price, ScaleMask mask, const PitchTracker* tracker, double sampleRate, int only) const noexcept
{
    auto ahead = state;
    for (int n = 0; n < kNotes; ++n)
    {
        ahead.origin[(size_t) n] = (int16_t) (only < 0 ? n : only);
        if (only >= 0 && n != only) ahead.cost[(size_t) n] = state.cost[(size_t) only] + price;
    }
    if (only >= 0) ahead.best = only;
    Way way;
    double last = m.time;
    bool voice = true;
    if (tracker != nullptr) tracker->beyond (m.time, [&] (const PitchTracker::Frame& f)
    {
        voice = voice && f.period > 0.0f;
        if (! voice || f.time <= last) return;
        way.cost += step (ahead, meant (tracker->noteOf (f.period)), (float) ((f.time - last) / sampleRate), price, mask);
        last = f.time;
    });
    if (ahead.best < 0) return way;
    way.cost += ahead.cost[(size_t) ahead.best];
    way.from = ahead.origin[(size_t) ahead.best];
    return way;
}

void NoteChooser::watchVibrato (float sung, double seconds) noexcept
{
    // without the trembling from pulse to pulse
    calm += (float) (1.0 - std::exp (-seconds / 0.012)) * (sung - calm);
    const float note = calm;
    // so many semitones back count as a turn: more in a wide vibrato, whose way is never straight
    const float turn = swings > 0 ? juce::jmax (0.22f, 0.35f * std::abs (swingFrom - swingTo)) : 0.22f;
    sinceExtreme += seconds;
    swing += seconds;
    if (direction == 0) { extreme = lastExtreme = note; direction = 1; sinceExtreme = swing = 0.0; }
    if ((note - extreme) * (float) direction >= 0.0f) { extreme = note; sinceExtreme = 0.0; }
    else if ((extreme - note) * (float) direction > turn)
    {
        const double half = swing - sinceExtreme;                      // from the last turning point to this one
        const float size = std::abs (extreme - lastExtreme);
        // a wide vibrato is a fast one: two notes in turn swing just as far, but slower
        const bool swinging = half > 0.05 && half < 0.27 && half * size < 0.15 && size > 0.3f && size < 3.0f;
        swings = swinging ? swings + 1 : 0;
        swingFrom = lastExtreme;
        swingTo = extreme;
        lastExtreme = extreme;
        swing = sinceExtreme;
        extreme = note;
        sinceExtreme = 0.0;
        direction = -direction;
    }
    if (swing > 0.32 || std::abs (note - 0.5f * (swingFrom + swingTo)) > 0.5f * std::abs (swingFrom - swingTo) + 0.4f) swings = 0;
    vibrato = juce::jlimit (0.0f, 1.0f, 0.5f * (float) swings);
}

int NoteChooser::choose (const Mark& m, double seconds, ScaleMask mask, const PitchTracker* tracker, double sampleRate) noexcept
{
    if (mask != lastMask) { lastMask = mask; fresh = true; }
    if (fresh || gap > 0.25)
    {
        state.cost.fill (0.0f);
        calm = m.note;
        direction = swings = 0;
        vibrato = 0.0f;
        fresh = false;
        said = -1;
    }
    else if (gap > 0.0)
        for (auto& c : state.cost) c = juce::jmin (c, kPrice * (float) juce::jmax (0.0, 1.0 - gap / 0.08));
    gap = 0.0;

    watchVibrato (m.note, seconds);
    const float price = kPrice + kVibratoPrice * vibrato;
    step (state, meant (m.note), (float) seconds, price, mask);

    // what comes next, as far as it is known: which note does the best way through it start from?
    const auto best = lookAhead (m, price, mask, tracker, sampleRate, -1);
    if (best.from < 0) return nearestScaleNote (m.note, mask);
    if (said >= 0 && best.from != said && lookAhead (m, price, mask, tracker, sampleRate, said).cost - best.cost < kMargin) return said;
    return said = best.from;
}

} // namespace stvox
