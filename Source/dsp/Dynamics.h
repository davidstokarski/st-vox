#pragma once
#include "../Params.h"

namespace stvox
{

/** Vocal gate: opens above one threshold, closes below a second, lower one after the hold time. */
class Gate
{
public:
    struct Params
    {
        bool on = true;
        float openDb = -90.0f, closeDb = -90.0f, holdMs = 60.0f, releaseMs = 45.0f;
        float depthDb = 80.0f;          // how far a closed gate turns down (80 = silence)
    };

    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* const* x, int numChannels, int n, const Params&) noexcept;

    std::atomic<bool> meterOpen { true };
    std::atomic<float> meterGain { 1.0f }, meterLevelDb { -120.0f };
    st::LevelHistory history;          // inDb = level, outDb = after the gate, grDb = gate gain

private:
    double fs = 48000.0;
    // the gains and coefficient of the last settings (the same values as working them out every block)
    double cachedFs = -1.0;
    float cachedOpenDb = 0.0f, cachedCloseDb = 0.0f, cachedDepthDb = 0.0f, cachedReleaseMs = 0.0f;
    float cachedOpenAt = 0.0f, cachedCloseAt = 0.0f, cachedShut = 0.0f, cachedRelease = 0.0f;
    st::dsp::OnePole detectorCut;
    float envelope = 0.0f, gain = 1.0f;
    bool open = true;
    int held = 0;
    float attack = 0.02f, release = 0.0005f, envAttack = 0.05f, envRelease = 0.001f;
    int frameCount = 0, framePeriod = 192;
    float frameIn = 0.0f, frameOut = 0.0f, frameGain = 0.0f;
};

//==============================================================================
/** De-esser. It reacts to how much of the voice is in the sibilant band compared with the whole, so it works the same on
    quiet and loud lines, and turns that band down with a dynamic bell (a shelf when the band reaches the top). */
class DeEsser
{
public:
    struct Params { bool on = true, listen = false; float amount = 0.0f; int intensity = 1; float lowHz = 5000.0f, highHz = 11000.0f; };

    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* const* x, int numChannels, int n, const Params&) noexcept;

    static float maxReductionDb (int intensity) noexcept;
    /** How sibilant (band level minus full level, dB) the voice must be before it is turned down. */
    static float thresholdDb (float amount) noexcept { return 2.0f - 26.0f * amount; }

    std::atomic<float> meterReductionDb { 0.0f };     // negative
    st::LevelHistory history;          // inDb = full level, outDb = level of the band, grDb = reduction of the band

private:
    double fs = 48000.0;
    double coeffFs = -1.0;
    float averageCoeff = 0.0f, gainAttackCoeff = 0.0f, gainReleaseCoeff = 0.0f;
    st::dsp::Svf bandLow, bandHigh, bell;
    float bandEnv = 0.0f, fullEnv = 0.0f, reduction = 0.0f;      // envelopes: mean squares
    float lastLow = 0.0f, lastHigh = 0.0f, applied = 0.0f;
    bool shelf = false;
    int sinceDesign = 0;
    int frameCount = 0, framePeriod = 192;
    float frameBand = 0.0f, frameFull = 0.0f, frameReduction = 0.0f;
};

//==============================================================================
/** Stereo-linked brickwall limiter with a short look-ahead (about 1 ms). */
class Limiter
{
public:
    void prepare (double sampleRate);
    void reset() noexcept;
    int latencySamples() const noexcept { return lookahead; }
    void process (float* const* x, int numChannels, int n, bool on, float ceilingDb) noexcept;

    std::atomic<float> meterReductionDb { 0.0f };     // negative

private:
    double fs = 48000.0;
    float cachedCeilingDb = 1.0e9f, cachedCeiling = 1.0f;
    int lookahead = 48, pos = 0;
    std::array<std::vector<float>, 2> delay;
    std::vector<float> wanted;          // gain each sample in the look-ahead needs
    std::vector<int> queue;             // sliding minimum
    int queueHead = 0, queueSize = 0;
    std::vector<float> box;             // moving average of the held minimum = a ramp that ends on time
    double boxSum = 0.0;
    float released = 1.0f, releaseCoeff = 0.001f;
    int slot = 0;                       // where the next sample goes in `wanted`
    int resting = 0;                    // samples since the last one that had to be held down or was recovering
};

} // namespace stvox
