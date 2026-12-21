#pragma once
#include <st_shell/st_shell.h>

namespace stvox
{

/** The bands Shape listens and corrects in: 1/3 octave, 80 Hz to 16 kHz. */
namespace shapebands
{
    constexpr int count = 24;
    inline double freq (int band) noexcept { return 80.0 * std::exp2 ((double) band / 3.0); }
}
using ShapeCurve = std::array<float, shapebands::count>;

/** The tonal balances Shape can aim for: average level of a finished vocal per band, in dB (only the shape counts). */
struct ShapeTargets
{
    static int count() noexcept;
    static const char* name (int index) noexcept;
    static const ShapeCurve& curve (int index) noexcept;
    /** A target with its level fitted to a measured voice (for drawing both in one display). */
    static ShapeCurve fitted (int index, const ShapeCurve& measured) noexcept;
};

/** Automatic EQ. It learns the average spectrum of the voice for a few seconds and works out the curve that brings it to a
    target balance; Amount scales that curve. Tilt leans the whole balance around 1 kHz. Dynamics evens out the spectrum
    from moment to moment: resonances and harsh syllables are held back, only where and when they stick out (spectral
    processing, Mixing only). */
class Shape
{
public:
    struct Params
    {
        bool on = true;
        float amount = 1.0f, tiltDb = 0.0f, dynamics = 0.0f, outputDb = 0.0f;
        int target = 0;
    };

    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;

    /** Latency of the spectral stage. With `spectral` off (Tracking) there is none and Dynamics is not available. */
    int spectralLatency() const noexcept { return stft.getLatencySamples(); }
    void setSpectral (bool) noexcept;

    void process (float* const* x, int numChannels, int n, const Params&) noexcept;

    // Learning. start / cancel / setMeasured: message thread; progress: any thread.
    void startAnalysis() noexcept     { command.store (1); }
    void cancelAnalysis() noexcept    { command.store (2); }
    bool isAnalysing() const noexcept { return analysing.load(); }
    /** 0..1: how much of the needed singing has been heard. */
    float progress() const noexcept   { return heard.load(); }
    /** Set once when an analysis finishes; the result is in measured(). */
    bool takeFinished() noexcept      { return finished.exchange (false); }

    void setMeasured (const ShapeCurve&) noexcept;
    void clearMeasured() noexcept;
    bool hasMeasured() const noexcept { return known.load(); }
    ShapeCurve measured() const noexcept;

    /** The correction in dB per band for a voice and settings (before the filters). */
    static ShapeCurve correction (const ShapeCurve& measured, bool known, const Params&) noexcept;
    /** The same as a smooth curve, for the display. */
    static float curveAt (const ShapeCurve&, double hz) noexcept;

    /** What Dynamics does right now, dB per display band (40 bands, 60 Hz .. 18 kHz). */
    static constexpr int kDynBands = 40;
    std::array<std::atomic<float>, kDynBands> meterDynamics {};
    static double dynamicsFreq (int band) noexcept { return 60.0 * std::pow (300.0, (double) band / (kDynBands - 1)); }

private:
    void analyse (float* const* x, int nc, int n) noexcept;
    void finishAnalysis() noexcept;
    void designFilters (const Params&) noexcept;
    void spectralFrame (st::dsp::StftProcessor&, int nc) noexcept;

    double fs = 48000.0;

    // the correction filters
    static constexpr double kBellQ = 3.2;
    std::array<st::dsp::Biquad, shapebands::count> filters;
    std::array<float, shapebands::count> gains {}, goals {}, designed {};
    int usable = shapebands::count;                     // bands below Nyquist
    std::array<std::array<float, shapebands::count>, shapebands::count> inverse {};   // wanted curve -> bell gains
    Params lastParams;
    uint32_t lastVersion = 0;
    bool designAgain = true;
    int sinceDesign = 0;
    st::dsp::LinearSmoother output { 1.0f };
    float levelMatch = 1.0f;                            // gives back the loudness the correction takes

    // the measured voice (written by either thread, versioned)
    std::array<std::atomic<float>, shapebands::count> profile {};
    std::atomic<bool> known { false };
    std::atomic<uint32_t> version { 0 };

    // learning
    std::atomic<int> command { 0 };
    std::atomic<bool> analysing { false }, finished { false };
    std::atomic<float> heard { 0.0f };
    std::array<st::dsp::Biquad, shapebands::count> listeners;
    std::array<double, shapebands::count> framePower {}, totalPower {};
    double frameEnergy = 0.0, loudest = 0.0;
    int frameLength = 960, frameFill = 0, framesHeard = 0, framesNeeded = 300;

    // spectral dynamics
    st::dsp::StftProcessor stft;
    bool spectral = true, spectralRunning = false;
    st::dsp::DelayLine plain;
    st::dsp::LinearSmoother dynamicsMix;
    float dynamicsAmount = 0.0f;
    std::vector<int> binBand;
    std::vector<float> binWeight;
    std::array<float, kDynBands> dynGain {}, dynMean {};
    std::array<float, kDynBands> dynNarrow {}, dynSurgeScale {}, nbInvWeightSum {};
    std::array<float, 11> nbWeights {};
    float frameAttack = 0.5f, frameRelease = 0.1f, meanCoeff = 0.02f;
    float glide64 = 0.03f;
    float lastOutputDb = 1.0e9f, cachedOutputGain = 1.0f;
};

} // namespace stvox
