#include "Scales.h"
#include <bit>
#include <cmath>

namespace stvox
{

namespace
{
    constexpr ScaleMask bits (std::initializer_list<int> notes)
    {
        ScaleMask m = 0;
        for (int n : notes) m = (ScaleMask) (m | (1 << n));
        return m;
    }

    constexpr ScaleMask shapes[kNumScales] = {
        kChromaticMask,
        bits ({ 0, 2, 4, 5, 7, 9, 11 }),    // major
        bits ({ 0, 2, 3, 5, 7, 8, 10 }),    // natural minor
        bits ({ 0, 2, 3, 5, 7, 8, 11 }),    // harmonic minor
        bits ({ 0, 2, 3, 5, 7, 9, 11 }),    // melodic minor
        bits ({ 0, 2, 3, 5, 7, 9, 10 }),    // dorian
        bits ({ 0, 2, 4, 5, 7, 9, 10 }),    // mixolydian
        bits ({ 0, 2, 4, 7, 9 }),           // major pentatonic
        bits ({ 0, 3, 5, 7, 10 }),          // minor pentatonic
        bits ({ 0, 3, 5, 6, 7, 10 }),       // blues
        kChromaticMask                      // custom (replaced by the user's notes)
    };
}

juce::StringArray getScaleNames()
{
    return { "Chromatic", "Major", "Natural Minor", "Harmonic Minor", "Melodic Minor", "Dorian", "Mixolydian",
             "Major Pentatonic", "Minor Pentatonic", "Blues", "Custom" };
}

juce::StringArray getRootNames()
{
    return { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
}

ScaleMask makeScaleMask (Scale scale, int root, ScaleMask customNotes) noexcept
{
    if (scale == Scale::custom)
    {
        const auto m = (ScaleMask) (customNotes & kChromaticMask);
        return m != 0 ? m : kChromaticMask;
    }
    const int shape = shapes[(size_t) juce::jlimit (0, kNumScales - 1, (int) scale)];
    const int r = ((root % 12) + 12) % 12;
    return (ScaleMask) (((shape << r) | (shape >> (12 - r))) & kChromaticMask);
}

int countNotes (ScaleMask m) noexcept { return std::popcount ((unsigned) (m & kChromaticMask)); }

int nearestScaleNote (float note, ScaleMask mask) noexcept
{
    if ((mask & kChromaticMask) == 0) mask = kChromaticMask;
    const int centre = (int) std::lround (note);
    int best = centre;
    float bestDistance = 1.0e9f;
    for (int n = centre - 7; n <= centre + 7; ++n)
    {
        if (! contains (mask, n)) continue;
        const float d = std::abs ((float) n - note);
        if (d < bestDistance - 1.0e-6f) { bestDistance = d; best = n; }
    }
    if (bestDistance > 1.0e8f)      // one-note scales can be up to 6 semitones away; always found within +-7
        best = centre;
    return best;
}

int moveInScale (int note, int steps, ScaleMask mask) noexcept
{
    if ((mask & kChromaticMask) == 0) mask = kChromaticMask;
    const int dir = steps < 0 ? -1 : 1;
    int remaining = std::abs (steps);
    while (remaining > 0)
    {
        note += dir;
        if (contains (mask, note)) --remaining;
    }
    return note;
}

juce::String noteName (int n, bool withOctave)
{
    const int pc = ((n % 12) + 12) % 12;
    const int octave = (n - pc) / 12 - 1;
    return getRootNames()[pc] + (withOctave ? juce::String (octave) : juce::String());
}

int intervalToSemitones (int note, int interval, Scale scale, ScaleMask mask) noexcept
{
    if (interval == 0) return 0;
    if (scale == Scale::chromatic) return juce::jlimit (-12, 12, interval);
    const int semis = moveInScale (note, interval, mask) - note;
    if (std::abs (semis) <= 12) return semis;
    // past an octave: the same pitch class, folded back into the octave next to the singer
    int folded = semis % 12;
    if (folded == 0) folded = semis > 0 ? 12 : -12;
    return folded;
}

juce::String intervalText (int interval, Scale scale, ScaleMask mask)
{
    if (interval == 0) return "Unison";
    const juce::String sign (interval > 0 ? "+" : "-");
    if (scale == Scale::chromatic) return sign + juce::String (std::abs (interval)) + " st";
    if (countNotes (mask) == 7 && scale != Scale::custom)
    {
        static const char* names[] = { "Unison", "2nd", "3rd", "4th", "5th", "6th", "7th", "Octave", "9th", "10th", "11th", "12th", "13th" };
        return juce::String (names[juce::jlimit (0, 12, std::abs (interval))]) + (interval > 0 ? " up" : " down");
    }
    return sign + juce::String (std::abs (interval)) + (std::abs (interval) == 1 ? " step" : " steps");
}

//==============================================================================
const std::vector<Voicing>& getVoicings()
{
    // scale steps above the sung note: 2 = third, 4 = fifth, 6 = seventh ...
    using V = Voicing::Voice;
    const V off {};
    static const std::vector<Voicing> voicings {
        { "Triad",                  "Triads",         { V { 2, 0, true }, V { 4, 0, true }, off, off } },
        { "Triad, 1st inversion",   "Triads",         { V { 2, -1, true }, V { 4, -1, true }, off, off } },
        { "Triad + octave",         "Triads",         { V { 2, 0, true }, V { 4, 0, true }, V { 7, 0, true }, off } },
        { "Triad, both sides",      "Triads",         { V { 2, 0, true }, V { 4, 0, true }, V { 2, -1, true }, V { 4, -1, true } } },
        { "Seventh",                "Seventh chords", { V { 2, 0, true }, V { 4, 0, true }, V { 6, 0, true }, off } },
        { "Seventh, 3rd inversion", "Seventh chords", { V { 2, 0, true }, V { 4, 0, true }, V { 6, -1, true }, off } },
        { "Seventh + octave down",  "Seventh chords", { V { 2, 0, true }, V { 4, 0, true }, V { 6, 0, true }, V { -7, 0, true } } },
        { "Drop 2",                 "Drops",          { V { 2, 0, true }, V { 4, -1, true }, V { 6, 0, true }, off } },
        { "Drop 3",                 "Drops",          { V { 2, -1, true }, V { 4, 0, true }, V { 6, 0, true }, off } },
        { "Drop 2 + 4",             "Drops",          { V { 2, -1, true }, V { 4, 0, true }, V { 6, -1, true }, off } },
        { "Ninth",                  "Tensions",       { V { 2, 0, true }, V { 6, 0, true }, V { 1, 1, true }, off } },
        { "Eleventh",               "Tensions",       { V { 4, 0, true }, V { 6, 0, true }, V { 3, 1, true }, off } },
        { "Thirteenth",             "Tensions",       { V { 2, 0, true }, V { 6, 0, true }, V { 5, 1, true }, off } },
        { "Tight cluster",          "Clusters",       { V { 1, 0, true }, V { 2, 0, true }, off, off } },
        { "Wide cluster",           "Clusters",       { V { -1, 0, true }, V { 1, 0, true }, V { 2, 0, true }, V { -2, 0, true } } },
        { "Third up",               "Others",         { V { 2, 0, true }, off, off, off } },
        { "Third up, sixth down",   "Others",         { V { 2, 0, true }, V { -5, 0, true }, off, off } },
        { "Sus 2",                  "Others",         { V { 1, 0, true }, V { 4, 0, true }, off, off } },
        { "Sus 4",                  "Others",         { V { 3, 0, true }, V { 4, 0, true }, off, off } },
        { "Power",                  "Others",         { V { 4, 0, true }, V { 7, 0, true }, off, off } },
        { "Octaves",                "Others",         { V { 7, 0, true }, V { -7, 0, true }, off, off } },
        { "Unison stack",           "Others",         { V { 0, 0, true }, V { 0, 0, true }, V { 0, 0, true }, V { 0, 0, true } } },
    };
    return voicings;
}

} // namespace stvox
