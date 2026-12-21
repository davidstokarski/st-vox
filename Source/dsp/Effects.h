#pragma once
#include "Pitch.h"
#include "Blocks.h"
#include "../Params.h"

namespace stvox
{

/** A long stereo line with smooth fractional reads (cubic Hermite). Either sample by sample: read (), write (), advance (),
    or in blocks no longer than blockFor (the shortest delay): read (ch, delays, ...), write (ch, x, n), advance (n). */
class EchoLine
{
public:
    void prepare (int maximumDelay);
    void reset() noexcept;
    void write (int ch, float x) noexcept { data[(size_t) ch][(size_t) pos] = x; }
    void write (int ch, const float* x, int n) noexcept;
    void advance (int n = 1) noexcept { pos = (pos + n) & mask; }
    /** delay >= 1 sample, read before the current sample is written. */
    float read (int ch, float delay) const noexcept
    {
        const float d = juce::jlimit (2.0f, (float) (mask - 3), delay);
        const int whole = (int) d;
        const auto& x = data[(size_t) ch];
        return between (x[(size_t) ((pos - whole + 1) & mask)], x[(size_t) ((pos - whole) & mask)],
                        x[(size_t) ((pos - whole - 1) & mask)], x[(size_t) ((pos - whole - 2) & mask)], d - (float) whole);
    }
    /** out[i] = read (ch, delays[i]) as if i samples had been written since. */
    void read (int ch, const float* delays, float* out, int n) const noexcept;
    /** How many samples can be read ahead before they are written. */
    static int blockFor (float shortest) noexcept { return juce::jmax (2, (int) juce::jmin (1.0e6f, shortest)) - 1; }

private:
    static float between (float a, float b, float c, float e, float t) noexcept
    {
        const float m1 = 0.5f * (c - a), m2 = 0.5f * (e - b), t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * b + (t3 - 2 * t2 + t) * m1 + (3 * t2 - 2 * t3) * c + (t3 - t2) * m2;
    }
    std::array<std::vector<float>, 2> data;
    int pos = 0, mask = 0;
};

/** Turns an effect down while the lead sings, and lets it bloom in the gaps. */
class Ducker
{
public:
    void prepare (double sampleRate) noexcept { fs = sampleRate; reset(); }
    void reset() noexcept { envelope = 0.0f; gain = 1.0f; }
    /** key: the lead. Multiplies l and r. */
    void process (const float* keyL, const float* keyR, float* l, float* r, int n, float amount) noexcept;
    std::atomic<float> meterGain { 1.0f };

private:
    double fs = 48000.0;
    double coeffFs = -1.0;                                  // the rate the coefficients below are for
    float attackCoeff = 0.0f, releaseCoeff = 0.0f, smoothCoeff = 0.0f;
    float envelope = 0.0f, gain = 1.0f;
};

//==============================================================================
/** Delay: Analog (dark, driven repeats), Multitap (up to six evenly spaced taps around the stereo field), Tape
    (wow and flutter, repeats that wear off), Dual (independent left and right times). Drive and Diffusion work on all of
    them. Wet output only. */
class VocalDelay
{
public:
    struct Params
    {
        bool on = false, pingPong = false;
        DelayType type = DelayType::analog;
        float secondsL = 0.35f, secondsR = 0.35f;        // R: Dual only
        float feedback = 0.3f, mod = 0.0f, drive = 0.0f, width = 0.6f, diffusion = 0.0f;
        int taps = 4;
        float lowCut = 20.0f, highCut = 20000.0f;
    };
    static constexpr float kMaxSeconds = 4.0f;

    void prepare (double sampleRate);
    void reset() noexcept;
    /** in: what is sent to the effect. out is overwritten. */
    void process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params&) noexcept;
    bool isSounding() const noexcept { return level > 0.0f; }

private:
    struct AllPass
    {
        std::vector<float> line;
        int pos = 0;
        void process (float* x, int n, float g) noexcept;       // n <= the line's length
    };
    struct Control;
    void move (Control&, int n, const Params&) noexcept;
    void echo (const float* inL, const float* inR, float* l, float* r, int n, const Control&, int start, const Params&) noexcept;
    void smear (float* l, float* r, int n, const Params&) noexcept;

    double fs = 48000.0;
    double coeffFs = -1.0;                                  // the rate the coefficients below are for
    float glideTape = 0.0f, glideOther = 0.0f, quick20 = 0.0f;
    EchoLine line;
    std::array<st::dsp::Biquad, 2> low, high;
    std::array<st::dsp::OnePole, 2> wear;
    std::array<std::array<AllPass, 3>, 2> diffusers;
    float timeL = 0.0f, timeR = 0.0f, feedback = 0.0f, width = 0.0f, level = 0.0f;
    float lastLow = -1.0f, lastHigh = -1.0f, diffused = 0.0f;
    double phase = 0.0, phase2 = 0.0;
    float drift = 0.0f, driftGoal = 0.0f;
    int driftWait = 0;
    float lastDrive = -1.0f, push = 1.0f, pull = 1.0f;
    DelayType type = DelayType::analog;
    juce::Random random { 0x4443 };
};

//==============================================================================
/** Hall, Plate and Ambience on the shared ST reverb. Wet output only. */
class VocalReverb
{
public:
    struct Params
    {
        bool on = false;
        ReverbType type = ReverbType::plate;
        float preDelayMs = 20.0f, decay = 2.0f, size = 0.5f, width = 1.0f, lowCut = 20.0f, highCut = 20000.0f;
    };
    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;
    void process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params&) noexcept;
    bool isSounding() const noexcept { return level > 0.0f; }

private:
    double fs = 48000.0;
    st::dsp::Reverb reverb;
    st::dsp::Biquad low, high;
    float lastLow = -1.0f, lastHigh = -1.0f, level = 0.0f;
};

//==============================================================================
/** Chorus, Flanger and Phaser. Wet only: the comb and the notches appear where it meets the dry voice. */
/** Low and high cut of an effect's sound, 12 dB per octave each; at the ends of their ranges they are out of the way. */
class WetFilter
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* l, float* r, int n, float lowCut, float highCut) noexcept;

private:
    double fs = 48000.0;
    st::dsp::Biquad low, high;
    float lastLow = -1.0f, lastHigh = -1.0f;
};

class Modulation
{
public:
    struct Params
    {
        bool on = false;
        ModType type = ModType::chorus;
        float hz = 0.6f, depth = 0.5f, width = 1.0f, manual = 0.5f, lowCut = 20.0f, highCut = 20000.0f;
    };
    void prepare (double sampleRate);
    void reset() noexcept;
    void process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params&) noexcept;
    bool isSounding() const noexcept { return level > 0.0f; }
    /** The sweep's position 0..1, for the display. */
    std::atomic<float> meterPhase { 0.0f };

private:
    double fs = 48000.0, phase = 0.0;
    double coeffFs = -1.0;
    float quick25 = 0.0f;
    EchoLine line;
    WetFilter filter;
    std::array<std::array<float, 6>, 2> stages {};
    std::array<float, 2> back {};
    float depth = 0.5f, width = 1.0f, manual = 0.5f, level = 0.0f;
    ModType type = ModType::chorus;
};

//==============================================================================
/** Two more takes of the lead, one on each side. Not delayed copies but the lead sung again from its pitch marks: each
    wanders in pitch and time on its own, so the sum does not comb like a chorus and holds up in mono.

      Spread   how far apart the takes stand
      Timbre   how different their voices are: one a little smaller, one a little bigger than the lead
      Detune   how far the pitch wanders from the lead, cents
      Timing   how late the takes are, ms
      and a low and high cut: thin, dark takes stay behind the lead */
class Doubler
{
public:
    struct Params { bool on = false; float spread = 0.6f, timbre = 0.35f, detune = 12.0f, timingMs = 18.0f, lowCut = 20.0f, highCut = 20000.0f, gain = 0.25f; };

    void prepare (double sampleRate);
    void reset() noexcept;
    /** lead, marks: from the Harmonizer. latency: how many samples the lead itself will come later. out is overwritten. */
    void process (const SampleRing& lead, const MarkTrack& marks, int latency, float* outL, float* outR, int n, const Params&) noexcept;
    bool isSounding() const noexcept { return level > 0.0f; }

private:
    struct Take
    {
        PsolaVoice voice;
        float pitch = 0.0f, pitchGoal = 0.0f, time = 0.0f, timeGoal = 0.0f;       // -1..1
        int wait = 0;
    };
    double fs = 48000.0;
    double coeffFs = -1.0;
    float quick25 = 0.0f;
    std::array<Take, 2> takes;
    WetFilter filter;
    float level = 0.0f, spread = 0.6f;
    juce::Random random { 0x4442 };
};

} // namespace stvox
