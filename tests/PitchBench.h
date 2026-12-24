#pragma once
#include "Singer.h"
#include "dsp/Tune.h"
#include <map>

namespace pitchbench
{

/** The Tune module alone, driven in blocks of 64: its output (latency taken off) and the marks it followed. */
struct Follow { std::vector<float> output; std::vector<stvox::Mark> marks; int latency = 0; };
Follow follow (const std::vector<float>& audio, double sampleRate, bool mixing, stvox::Tune::Params);

/** Percentages, cents and decibels: lower is better everywhere. */
struct Score
{
    double missed = 0.0, wrong = 0.0, invented = 0.0;   // voice not found, off by more than 0.8 semitones, found where there is none
    double slips = 0.0;                                 // marks that don't follow the last one by exactly one pulse
    double cents = 0.0, cents95 = 0.0;                  // pitch error, median and 95 %
    double colour = 0.0, colour95 = 0.0;                // third-octave levels of a transposition against the same thing really sung there
    double off = 0.0, blips = 0.0;                      // time on another note than the one meant; notes nobody sang, per ten seconds
    Score& operator+= (const Score& o)
    {
        missed += o.missed; wrong += o.wrong; invented += o.invented; slips += o.slips; cents += o.cents; cents95 += o.cents95; colour += o.colour; colour95 += o.colour95; off += o.off; blips += o.blips;
        return *this;
    }
    Score operator/ (double d) const { return { missed / d, wrong / d, invented / d, slips / d, cents / d, cents95 / d, colour / d, colour95 / d, off / d, blips / d }; }
};
Score measure (const Singer::Scenario&, double sampleRate, bool mixing);

/** The average of each scenario over four voices, from a bass to a soprano, sung on several threads. */
std::map<juce::String, Score> averages (bool mixing, const juce::StringArray& names);

/** A harmony voice on one held key while the lead sings a scenario: how much of the time it is more than 0.3 semitones off the key, in %. */
double awayFromKey (const Singer::Scenario&, double sampleRate, bool mixing);

/** Notes that rise out of an "s" or out of silence, sung a fifth higher: how much quieter than the rest of its note the first
    tenth of a second is, in dB, in the worst note. (It is when the marks start at the wrong place of the waveform.) */
double weakestStart (double sampleRate, bool mixing);

/** Finds the key of random songs, one per key and mode: phrases of a few notes that mostly end on the root chord, sung a little off
    pitch with slides and vibrato by somebody up to a third of a semitone flat or sharp. Then of songs without any key. */
struct KeyScore { int songs = 0, answered = 0, sameNotes = 0, exact = 0, keyless = 0, keylessAnswered = 0; double seconds = 0.0; };
KeyScore keysFound (bool mixing, int rounds, int seed, double miss = 0.2);     // miss: how far off single notes are at most, in semitones

/** Somebody holds a pitch halfway between two notes, trembling: how often in ten seconds the note chosen changes. */
int changesBetweenNotes (int seed);

int run (const juce::StringArray& args);
int writeMarks (const juce::StringArray& args);
int writeScenario (const juce::StringArray& args);
int followClips (const juce::StringArray& args);

} // namespace pitchbench
