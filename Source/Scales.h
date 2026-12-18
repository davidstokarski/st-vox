#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <vector>

namespace stvox
{

/** Musical scales shared by Tune and Harmonies. The order is permanent (it is the `scale` parameter's value). */
enum class Scale { chromatic, major, naturalMinor, harmonicMinor, melodicMinor, dorian, mixolydian,
                   majorPentatonic, minorPentatonic, blues, custom };
inline constexpr int kNumScales = 11;

/** A set of pitch classes (bit 0 = C ... bit 11 = B). Never empty once made with makeScaleMask. */
using ScaleMask = uint16_t;
inline constexpr ScaleMask kChromaticMask = 0x0fff;

juce::StringArray getScaleNames();
juce::StringArray getRootNames();       // C, C#, D ...
/** Pitch classes of a scale. Custom uses `customNotes` as absolute pitch classes (the root is ignored). */
ScaleMask makeScaleMask (Scale, int root, ScaleMask customNotes) noexcept;
/** Number of notes in a mask. */
int countNotes (ScaleMask) noexcept;

inline bool contains (ScaleMask m, int note) noexcept { return ((m >> (((note % 12) + 12) % 12)) & 1) != 0; }

/** The scale note nearest to a (fractional) MIDI note. Ties go down. */
int nearestScaleNote (float note, ScaleMask) noexcept;
/** Moves `steps` scale notes up (+) or down (-) from a scale note. */
int moveInScale (int note, int steps, ScaleMask) noexcept;

/** "A4", "C#3" (MIDI note 60 is C4, so the reference A is A4). */
juce::String noteName (int midiNote, bool withOctave = true);

/** How far an interval setting moves a voice, in semitones, from the scale note `note`:
    chromatic scales count semitones, other scales count scale steps. The result stays within an octave of the note, so
    sparse custom scales don't make harmonies leap. */
int intervalToSemitones (int note, int interval, Scale, ScaleMask) noexcept;
/** Text of an interval setting: "+4 st" (chromatic), "3rd up" (7-note scales) or "+2 steps". */
juce::String intervalText (int interval, Scale, ScaleMask);

//==============================================================================
/** A chord voicing: intervals in scale steps for the four voice pairs (0 = unused) with an octave shift each. */
struct Voicing
{
    const char* name;
    const char* group;
    struct Voice { int steps = 0, octave = 0; bool on = false; };
    std::array<Voice, 4> pairs;
};
const std::vector<Voicing>& getVoicings();

} // namespace stvox
