#include "Engine.h"
#include "Blocks.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    constexpr double kTuneMixingMs = 34.0, kTuneTrackingMs = 10.0;
    constexpr double kHarmonyMixingMs = 12.0, kHarmonyTrackingMs = 6.0;
}

void Engine::prepare (double sampleRate, int maxBlock, const Routing& r)
{
    fs = sampleRate;
    const int most = (int) std::ceil (fs * kTuneMixingMs * 0.001) + 8;
    tune.prepare (fs, most);
    gate.prepare (fs);
    shape.prepare (fs, maxBlock);
    ess.prepare (fs);
    eq.prepare (fs);
    comp.prepare (fs, maxBlock);
    sat.prepare (fs, maxBlock);
    harmonizer.prepare (fs);
    delay.prepare (fs);
    reverb.prepare (fs, maxBlock);
    modulation.prepare (fs);
    doubler.prepare (fs);
    for (auto* d : { &delayDuck, &reverbDuck, &modDuck }) d->prepare (fs);
    limiter.prepare (fs);

    leadDelay.prepare (2, (int) std::ceil (fs * kHarmonyMixingMs * 0.001) + 8);
    dryDelay.prepare (2, (int) std::ceil (fs * 0.2) + 8192);
    for (auto* s : { &inputGain, &outputGain, &leadGain }) s->prepare (fs, 20.0);
    for (auto* m : { &delayMix, &reverbMix, &modMix }) for (auto* s : { &m->main, &m->harmonies, &m->toReverb }) s->prepare (fs, 20.0);
    doublerToReverb.prepare (fs, 20.0);
    bypass.prepare (fs, 10.0);
    setRouting (r);
}

void Engine::setRouting (const Routing& r) noexcept
{
    routing = r;
    tuneLatency = juce::roundToInt (fs * 0.001 * (r.mixing ? kTuneMixingMs : r.tune ? kTuneTrackingMs : 0.0));
    spectralLatency = r.mixing ? shape.spectralLatency() : 0;
    satLatency = sat.latencySamples();
    harmonyLatency = r.mixing ? juce::roundToInt (fs * kHarmonyMixingMs * 0.001) : 0;
    totalLatency = tuneLatency + spectralLatency + satLatency + harmonyLatency + limiter.latencySamples();

    tune.setLatency (tuneLatency, ! r.mixing);
    shape.setSpectral (r.mixing);
    harmonizer.setLatency (r.mixing ? harmonyLatency : juce::roundToInt (fs * kHarmonyTrackingMs * 0.001));
    leadDelay.setDelay (harmonyLatency);
    dryDelay.setDelay (totalLatency);
    reset();
}

void Engine::reset() noexcept
{
    tune.reset();
    gate.reset();
    shape.reset();
    ess.reset();
    eq.reset();
    comp.reset();
    sat.reset();
    harmonizer.reset();
    delay.reset();
    reverb.reset();
    modulation.reset();
    doubler.reset();
    for (auto* d : { &delayDuck, &reverbDuck, &modDuck }) d->reset();
    limiter.reset();
    leadDelay.reset();
    dryDelay.reset();
    for (auto* s : { &inputGain, &outputGain, &leadGain, &bypass }) s->setCurrentAndTarget (s->getTarget());
    orderFade = 1.0f;
    orderWait = 0;
    fresh = true;
}

/** Gate, Shape, De-Esser, EQ, Compressor and Saturation in the chosen order. */
void Engine::runModules (float* const* x, int nc, int n, const EngineSettings& s) noexcept
{
    // a new order waits until the voice has been faded out and has left the modules
    if (s.order != orderNumber || orderFade < 1.0f)
    {
        const float step = (float) (1.0 / (fs * 0.004));
        const bool leaving = s.order != orderNumber;
        for (int i = 0; i < n; ++i)
        {
            orderFade = leaving ? juce::jmax (0.0f, orderFade - step) : juce::jmin (1.0f, orderFade + step);
            for (int c = 0; c < nc; ++c) x[c][i] *= orderFade;
        }
        if (leaving && orderFade <= 0.0f && (orderWait += n) > spectralLatency + satLatency + 256)
        {
            orderNumber = s.order;
            order = ModuleOrder::fromNumber (orderNumber);
            orderWait = 0;
        }
        if (! leaving) orderWait = 0;
    }

    for (auto m : order.modules)
        switch (m)
        {
            case ModuleId::gate:       gate.process (x, nc, n, s.gate); break;
            case ModuleId::shape:      shape.process (x, nc, n, s.shape); break;
            case ModuleId::deEsser:    ess.process (x, nc, n, s.ess); break;
            case ModuleId::eq:
            {
                auto settings = s.eq;
                settings.audition = auditionBand.load (std::memory_order_relaxed);
                eq.process (x, nc, n, settings);
                break;
            }
            case ModuleId::compressor: comp.process (x, nc, n, s.comp); break;
            case ModuleId::saturation: sat.process (x, nc, n, s.sat); break;
            case ModuleId::tune:
            case ModuleId::count:
            default: break;
        }
}

void Engine::process (float* left, float* right, int n, const EngineSettings& s) noexcept
{
    jassert (n <= kBlock);
    Row dryL, dryR;
    std::copy_n (left, n, dryL.v);
    std::copy_n (right, n, dryR.v);
    dryDelay.processChannel (0, dryL, n);
    dryDelay.processChannel (1, dryR, n);
    dryDelay.advance (n);

    if (fresh)
    {
        fresh = false;
        inputGain.setCurrentAndTarget (dbToGain (s.inputDb));
        outputGain.setCurrentAndTarget (dbToGain (s.outputDb));
        leadGain.setCurrentAndTarget (s.mainGain);
        bypass.setCurrentAndTarget (s.bypass ? 1.0f : 0.0f);
        orderNumber = s.order;
        order = ModuleOrder::fromNumber (orderNumber);
    }
    float* x[2] { left, right };
    inputGain.setTarget (dbToGain (s.inputDb));
    applyGain (inputGain, x, 2, n);
    if (inputMeter != nullptr) inputMeter->push (x, 2, n);

    // ---- correction ----
    const bool mono = ! routing.stereo;
    const int nc = mono ? 1 : 2;
    if (mono) for (int i = 0; i < n; ++i) left[i] = 0.5f * (left[i] + right[i]);

    const bool needsPitch = harmonizer.isActive (s.harmonies) || s.doubler.on || doubler.isSounding() || watchPitch.load (std::memory_order_relaxed);
    tune.process (x, nc, n, s.tune, needsPitch);
    if (preAnalyzer != nullptr) preAnalyzer->push (x, nc, n);
    runModules (x, nc, n, s);
    if (postAnalyzer != nullptr) postAnalyzer->push (x, nc, n);

    // ---- harmonies ----
    const int solo = soloVoices.load (std::memory_order_relaxed);
    Row harmL, harmR, middle;
    if (mono) { std::copy_n (left, n, right); std::copy_n (left, n, middle.v); }
    else for (int i = 0; i < n; ++i) middle[i] = 0.5f * (left[i] + right[i]);
    harmonizer.process (middle, n, tune.outputMarks(), spectralLatency + satLatency, s.harmonies, solo, harmL, harmR);
    leadDelay.processChannel (0, left, n);
    leadDelay.processChannel (1, right, n);
    leadDelay.advance (n);

    // ---- lead level and effects ----
    leadGain.setTarget (solo != 0 ? 0.0f : s.mainGain);
    applyGain (leadGain, x, 2, n);
    leadPeak.push (juce::jmax (peakOf (left, n), peakOf (right, n)));

    Row sumL, sumR, roomL, roomR;                                 // room: what the other effects send into the reverb
    std::fill_n (roomL.v, n, 0.0f);
    std::fill_n (roomR.v, n, 0.0f);
    for (int i = 0; i < n; ++i) { sumL[i] = left[i] + harmL[i]; sumR[i] = right[i] + harmR[i]; }

    auto sendOn = [&] (LinearSmoother& amount, const Row& l, const Row& r)
    {
        Row on;
        amount.fillRamp (on, n);
        for (int i = 0; i < n; ++i) roomL[i] += on[i] * l[i];
        for (int i = 0; i < n; ++i) roomR[i] += on[i] * r[i];
    };
    auto run = [&] (auto& effect, const auto& params, const EngineSettings::Send& send, Mix& mix, Ducker& duck, PeakTap& tap, bool isReverb = false)
    {
        mix.main.setTarget (send.main);
        mix.harmonies.setTarget (send.harmonies);
        mix.toReverb.setTarget (send.toReverb);
        if (! params.on && ! effect.isSounding())
        {
            mix.main.skip (n);
            mix.harmonies.skip (n);
            mix.toReverb.skip (n);
            return;
        }
        Row inL, inR, outL, outR, a, b;
        mix.main.fillRamp (a, n);
        mix.harmonies.fillRamp (b, n);
        for (int i = 0; i < n; ++i) inL[i] = a[i] * left[i] + b[i] * harmL[i];
        for (int i = 0; i < n; ++i) inR[i] = a[i] * right[i] + b[i] * harmR[i];
        if (isReverb)
        {
            juce::FloatVectorOperations::add (inL, roomL, n);
            juce::FloatVectorOperations::add (inR, roomR, n);
        }
        effect.process (inL, inR, outL, outR, n, params);
        duck.process (left, right, outL, outR, n, send.duck);
        tap.push (juce::jmax (peakOf (outL, n), peakOf (outR, n)));
        juce::FloatVectorOperations::add (sumL, outL, n);
        juce::FloatVectorOperations::add (sumR, outR, n);
        sendOn (mix.toReverb, outL, outR);
    };
    run (delay, s.delay, s.delaySend, delayMix, delayDuck, delayPeak);
    run (modulation, s.mod, s.modSend, modMix, modDuck, modPeak);
    doublerToReverb.setTarget (s.doublerToReverb);
    if (s.doubler.on || doubler.isSounding())
    {
        // the takes follow the lead's fader
        auto params = s.doubler;
        params.gain *= solo != 0 ? 0.0f : s.mainGain;
        Row l, r;
        doubler.process (harmonizer.lead(), harmonizer.leadMarks(), harmonyLatency > 0 ? harmonyLatency : juce::roundToInt (fs * kHarmonyTrackingMs * 0.001), l, r, n, params);
        doublerPeak.push (juce::jmax (peakOf (l, n), peakOf (r, n)));
        juce::FloatVectorOperations::add (sumL, l, n);
        juce::FloatVectorOperations::add (sumR, r, n);
        sendOn (doublerToReverb, l, r);
    }
    else doublerToReverb.skip (n);
    run (reverb, s.reverb, s.reverbSend, reverbMix, reverbDuck, reverbPeak, true);

    // ---- output ----
    float* sum[2] { sumL, sumR };
    limiter.process (sum, 2, n, s.limiterOn, s.limiterDb);
    outputGain.setTarget (dbToGain (s.outputDb));
    bypass.setTarget (s.bypass ? 1.0f : 0.0f);
    Row g, b;
    outputGain.fillRamp (g, n);
    bypass.fillRamp (b, n);
    for (int c = 0; c < 2; ++c)
    {
        const float* wet = sum[c];
        const float* dry = c == 0 ? dryL : dryR;
        float* out = x[c];
        for (int i = 0; i < n; ++i)
        {
            const float y = wet[i] * g[i];
            const float l = std::abs (y) <= std::numeric_limits<float>::max() ? y : 0.0f;       // not finite: silence
            out[i] = l + b[i] * (dry[i] - l);
        }
    }
}

} // namespace stvox
