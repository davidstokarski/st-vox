#pragma once
#include "Pitch.h"
#include "../Params.h"

namespace stvox
{

/** Eight harmony voices sung by the processed lead vocal.

    A voice has a line of its own: the note that belongs to the lead's note. It sings that with the lead's vibrato and
    drift on top. While the lead is on its way from one note to the next, the voice is on its way between its own two notes,
    just as far along: the interval changes gradually with the lead's pitch and not at the moment the lead's note does.

    Scale mode: each voice follows the lead at an interval (scale steps; semitones in Chromatic). MIDI mode: the voices
    are shared out evenly over the held notes. Voices are PSOLA resyntheses of the lead at the pitch marks of Tune. */
class Harmonizer
{
public:
    struct Voice { bool on = false; int interval = 0, octave = 0; float gain = 0.0f, pan = 0.0f, formant = 0.0f; };
    struct Params
    {
        bool on = true;
        std::array<Voice, limits::numVoices> voices;
        float level = 1.0f, width = 1.0f, randomPitch = 0.0f, randomTime = 0.0f;
        float lowCut = 20.0f, highCut = 20000.0f;
        bool snap = false, midi = false, hold = false, unison = false, formants = true;
        int unisonVoices = 2;
        float spread = 0.0f;          // cents
        Scale scale = Scale::chromatic;
        ScaleMask mask = 0xfff;
    };

    void prepare (double sampleRate);
    void reset() noexcept;
    void setLatency (int samples) noexcept { latency = samples; }

    void noteOn (int note) noexcept;
    void noteOff (int note) noexcept;
    void allNotesOff() noexcept;
    /** The held notes end when the host stops. */
    void playbackStopped (const Params&) noexcept;

    /** in: the finished lead (the middle, if it is stereo). marks: Tune's output marks; markDelay: samples between Tune's output and `in`.
        outL / outR are overwritten. */
    void process (const float* in, int n, const MarkTrack& marks, int markDelay, const Params&, int soloMask, float* outL, float* outR) noexcept;

    bool isActive (const Params& p) const noexcept;

    /** The finished lead and its pitch marks in the same time base: the doubler sings from them too. */
    const SampleRing& lead() const noexcept { return ring; }
    const MarkTrack& leadMarks() const noexcept { return marks; }

    /** For the stage display: the note each voice sings right now (0 = silent) and its level. */
    std::array<std::atomic<float>, limits::numVoices> meterNote {}, meterLevel {};
    std::array<std::atomic<int>, limits::numVoices> midiNote {};    // the MIDI note a voice is assigned to (-1 none)

private:
    struct State
    {
        PsolaVoice psola;
        float gain = 0.0f, pan = 0.0f;
        float line = 0.0f, glide = 0.0f;     // the note of the voice; what is left of the last one after a change of the settings
        int setting = 0;
        bool started = false;
        // slow random movement: a smoothed walk toward random points
        float pitchNow = 0.0f, pitchGoal = 0.0f, timeNow = 0.0f, timeGoal = 0.0f;
        int wait = 0;
        int note = -1;               // MIDI note
        float detune = 0.0f;         // unison, -1..1
        float level = 0.0f;
    };
    void assignVoices (const Params&) noexcept;
    void wander (State&, int n) noexcept;
    void describe (Mark&) noexcept;

    double fs = 48000.0;
    int latency = 0;
    SampleRing ring;
    MarkTrack marks;
    int64_t marksRead = 0;
    std::array<State, limits::numVoices> states;
    std::array<st::dsp::Biquad, 2> lowCut, highCut;
    float lastLow = -1.0f, lastHigh = -1.0f;
    juce::Random random { 0x5756 };

    // MIDI: held notes, oldest first, then what the voices sing (which outlives the keys while Hold is on)
    std::array<int, 128> held {};
    int numHeld = 0;
    std::array<int, limits::numVoices> sung {};
    int numSung = 0;
    bool notesChanged = false, waitingForNew = false;
    int lastSetup = -1;
    // the lead, taken apart: the pitch it moves around and whether it is on its way
    float centre = 0.0f, calm = 0.0f, settled = 0.0f, stillFor = 0.0f, lastNote = 0.0f;
    bool leadSounds = false;
    float levelDecay64 = 0.99f;
};

} // namespace stvox
