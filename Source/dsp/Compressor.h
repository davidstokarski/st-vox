#pragma once
#include "../Params.h"

namespace stvox
{

/** The vocal compressor: three characters behind one amount knob.

      Opto    smooth and slow: gentle attack, a release that first lets go quickly and then takes its time.
              Comp / Limit.
      FET     fast and firm: ratio 4:1, 6:1 or 10:1.
      Multi   three bands pulled together from above and below.

    The amount lowers the threshold; a part of the expected gain reduction is made up automatically, so turning it up
    changes density more than loudness. Attack and Release lean on the character's own times (50 % = as it is), the
    detector's low cut keeps plosives and rumble from pumping, Mix blends the uncompressed voice back in. The tube stage
    behind every type gets its colour in the Saturator's oversampled section. */
class Compressor
{
public:
    struct Params
    {
        bool on = true;
        CompType type = CompType::opto;
        float amount = 0.0f;          // 0..1 of the current type
        float outputDb = 0.0f;
        bool limit = false;           // opto
        int ratio = 0;                // fet: 4, 6, 10
        float attack = 0.5f, release = 0.5f;      // 0..1, fast to slow
        float detectorCutHz = 110.0f;             // opto, fet
        float mix = 1.0f;
        int mode = 1;                 // multi: Dense, Balanced, Mid Focus
    };

    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;
    void process (float* const* x, int numChannels, int n, const Params&) noexcept;

    // What the settings mean (also used by the display)
    static float thresholdDb (CompType, float amount) noexcept;
    static float amountForThreshold (CompType, float db) noexcept;
    /** Static curve: gain change (dB, negative = reduction) at a level, without make-up. */
    static float staticGainDb (const Params&, float levelDb) noexcept;
    static float makeUpDb (const Params&) noexcept;
    /** The times a setting stands for (ms; opto: its slow release, Multi: the middle band). */
    static float attackMs (const Params&) noexcept;
    static float releaseMs (const Params&) noexcept;

    std::atomic<float> meterReductionDb { 0.0f };
    /** Multi: signed gain change of a band (low, mid, high), + = lifted. Any thread. */
    float bandGainDb (int band) const noexcept { return bands[(size_t) band].getGainChangeDb(); }
    st::LevelHistory history;         // inDb, outDb, grDb (without make-up)

private:
    void detect (const float* const* x, int numChannels, int n, const Params&, float* wantedDb) noexcept;
    void applyGains (float* const* x, int numChannels, int n, const float* gainDb, bool multi) noexcept;
    void processMulti (juce::AudioBuffer<float>& io, int n, const Params&) noexcept;
    static float multiDepth (const Params&) noexcept;
    static st::dsp::UpDownCompressor::Params bandParams (int band, const Params&) noexcept;

    double fs = 48000.0;
    st::dsp::OnePole detectorCut;
    float square = 0.0f, peakEnv = 0.0f;
    float fast = 0.0f, slow = 0.0f;            // dB of reduction (opto: two stages of release)
    float gainDb = 0.0f;                        // applied
    st::dsp::LinearSmoother makeUp, multiMakeUp, output { 1.0f }, blend { 1.0f };
    float lastDetectorCut = 110.0f;
    CompType current = CompType::opto;

    st::dsp::Crossover crossover;
    std::array<st::dsp::UpDownCompressor, 3> bands;
    std::array<juce::AudioBuffer<float>, st::dsp::Crossover::kMaxBands> bandBuffers;
    juce::AudioBuffer<float> dry;
    float multiMix = 0.0f;

    int frameCount = 0, framePeriod = 192;
    float frameIn = 0.0f, frameOut = 0.0f, frameGr = 0.0f;

    // cached coefficients (avoid per-block std::pow / std::exp)
    float glideCoeff = 0.1f, optoRmsCoeff = 0.01f, fetRmsCoeff = 0.02f, optoPeakRelCoeff = 0.002f, fetPeakRelCoeff = 0.005f;
    float multiStep = 0.001f;
    float lastOutputDb = 1.0e9f, cachedOutputGain = 1.0f;
    bool ballisticsValid = false;
    CompType cachedBalType = CompType::opto;
    bool cachedBalLimit = false;
    float cachedBalAttack = -1.0f, cachedBalRelease = -1.0f;
    float cachedFetAttack = 0.0f, cachedFetRelease = 0.0f;
    float cachedFastAttack = 0.0f, cachedFastRelease = 0.0f, cachedSlowAttack = 0.0f, cachedSlowRelease = 0.0f;
    bool multiParamsValid = false;
    int cachedMultiMode = -1;
    float cachedMultiAmount = -1.0f, cachedMultiAttack = -1.0f, cachedMultiRelease = -1.0f;
};

} // namespace stvox
