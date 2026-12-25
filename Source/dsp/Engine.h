#pragma once
#include "Tune.h"
#include "Dynamics.h"
#include "Shape.h"
#include "VocalEq.h"
#include "Compressor.h"
#include "Saturation.h"
#include "Harmonizer.h"
#include "Effects.h"

namespace stvox
{

struct EngineSettings
{
    float inputDb = 0.0f, outputDb = 0.0f, limiterDb = 0.0f;
    bool limiterOn = true, bypass = false;

    Tune::Params tune;
    Gate::Params gate;
    Shape::Params shape;
    DeEsser::Params ess;
    VocalEq::Params eq;
    Compressor::Params comp;
    Saturation::Params sat;
    int order = 0;                      // ModuleOrder of everything behind Tune

    Harmonizer::Params harmonies;
    float mainGain = 1.0f;              // 0 when muted

    /** How much of the lead and of the harmonies goes into an effect, how far the lead ducks it, and how much of the
        effect goes on into the reverb. */
    struct Send { float main = 0.0f, harmonies = 0.0f, duck = 0.0f, toReverb = 0.0f; };
    VocalDelay::Params delay;     Send delaySend;
    VocalReverb::Params reverb;   Send reverbSend;
    Modulation::Params mod;       Send modSend;
    Doubler::Params doubler;
    float doublerToReverb = 0.0f;
};

/** Highest peak since the last read (audio thread writes, one UI reader). */
struct PeakTap
{
    std::atomic<float> value { 0.0f };
    void push (float p) noexcept { if (p > value.load (std::memory_order_relaxed)) value.store (p, std::memory_order_relaxed); }
    float read() noexcept { return value.exchange (0.0f); }
};

/** The complete vocal chain.

        in -> Tune -> Gate -> Shape -> De-Esser -> EQ -> Compressor -> Saturation -+-> lead level -+-> sum -> limiter -> out
                      (these six in any order)                                     |               |
                                                                                   +-> 8 harmonies-+-> Delay, Modulation -+-> Reverb
                                                                                   +-> Doubler ---------------------------+

    Everything works in mono and in stereo; a stereo voice is tuned as one (the pitch is read from its middle) and the
    harmonies and the doubler sing its middle. A new order of the modules takes effect in a gap of about 30 ms, once the
    modules have run empty, so nothing clicks and the latency stays.

    Latency is fixed by the routing, never by a module's settings:
      Mixing     Tune, the spectral stage of Shape, the oversampled saturation, the harmonies (the lead waits for them)
                 and the limiter are all aligned.
      Tracking   only the oversampling filters and the limiter, plus about 10 ms while Tune is on; Shape's Dynamics and
                 the formants of the harmonies are off, and the harmonies may trail the lead by a few milliseconds. */
class Engine
{
public:
    struct Routing
    {
        bool mixing = true, stereo = false, tune = false;
        bool operator== (const Routing& o) const noexcept { return mixing == o.mixing && stereo == o.stereo && (mixing || tune == o.tune); }
    };

    void prepare (double sampleRate, int maxBlock, const Routing&);
    /** Re-times everything for a routing and clears the state. Not concurrently with process(). */
    void setRouting (const Routing&) noexcept;
    const Routing& getRouting() const noexcept { return routing; }
    void reset() noexcept;

    int getLatencySamples() const noexcept { return totalLatency; }
    double getSampleRate() const noexcept { return fs; }

    /** io: stereo in and out, n <= 64. */
    void process (float* left, float* right, int n, const EngineSettings&) noexcept;

    Tune tune;
    Gate gate;
    Shape shape;
    DeEsser ess;
    VocalEq eq;
    Compressor comp;
    Saturation sat;
    Harmonizer harmonizer;
    VocalDelay delay;
    VocalReverb reverb;
    Modulation modulation;
    Doubler doubler;
    Ducker delayDuck, reverbDuck, modDuck;
    Limiter limiter;

    // taps for the display
    st::MeterSource* inputMeter = nullptr;
    st::AnalyzerSource* preAnalyzer = nullptr;       // before the modules behind Tune
    st::AnalyzerSource* postAnalyzer = nullptr;      // after the correction section
    PeakTap leadPeak, delayPeak, reverbPeak, modPeak, doublerPeak;

    /** Session-only listening aids (written by the editor). */
    std::atomic<int> auditionBand { -1 }, soloVoices { 0 };
    /** The pitch display is on screen: follow the pitch even while Tune and the harmonies are off. */
    std::atomic<bool> watchPitch { false };
    /** The same for the card in the multiview, which any number of windows can show: every frame of a card asks for one more
        second, so the pitch is let go of by itself once no card is left. Message thread. */
    void watchPitchForCard() noexcept { cardWatch.store ((int) fs, std::memory_order_relaxed); }

private:
    double fs = 48000.0;
    std::atomic<int> cardWatch { 0 };      // samples left; a lost countdown step does no harm
    Routing routing;
    int tuneLatency = 0, spectralLatency = 0, satLatency = 0, harmonyLatency = 0, totalLatency = 0;
    st::dsp::DelayLine leadDelay, dryDelay;
    st::dsp::LinearSmoother inputGain { 1.0f }, outputGain { 1.0f }, leadGain { 1.0f }, bypass;
    ModuleOrder order;
    int orderNumber = 0;
    float orderFade = 1.0f;             // gain into the modules: 0 while they run empty for a new order
    float orderFadeStep = 0.005f;
    int orderWait = 0;
    int trackingHarmonyLatency = 0;
    float lastInputDb = 1.0e9f, cachedInputGain = 1.0f;
    float lastOutputDb = 1.0e9f, cachedOutputGain = 1.0f;
    bool fresh = true;                  // the first block after a reset starts at its levels instead of gliding there
    struct Mix { st::dsp::LinearSmoother main, harmonies, toReverb; } delayMix, reverbMix, modMix;
    st::dsp::LinearSmoother doublerToReverb;

    void runModules (float* const* x, int numChannels, int n, const EngineSettings&) noexcept;
};

} // namespace stvox
