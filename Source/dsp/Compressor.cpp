#include "Compressor.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    constexpr float kNominal = -18.0f;        // the level a vocal is expected to arrive at

    float softKnee (float over, float knee, float slope) noexcept       // dB above the threshold -> gain (negative)
    {
        if (over <= -knee * 0.5f) return 0.0f;
        if (over >= knee * 0.5f)  return over * slope;
        const float t = over + knee * 0.5f;
        return slope * t * t / (2.0f * knee);
    }

    struct Curve { float threshold, ratio, knee; };
    Curve curveFor (const Compressor::Params& p) noexcept
    {
        const float t = Compressor::thresholdDb (p.type, p.amount);
        if (p.type == CompType::opto) return p.limit ? Curve { t, 12.0f, 8.0f } : Curve { t, 3.2f, 14.0f };
        static constexpr float ratios[] = { 4.0f, 6.0f, 10.0f };
        static constexpr float knees[]  = { 6.0f, 5.0f, 9.0f };
        const int r = juce::jlimit (0, 2, p.ratio);
        return { t, ratios[r], knees[r] };
    }
}

float Compressor::thresholdDb (CompType type, float amount) noexcept
{
    switch (type)
    {
        case CompType::opto: return 4.0f - 44.0f * amount;
        case CompType::fet:  return 2.0f - 44.0f * amount;
        case CompType::multi:
        default:             return -6.0f - 34.0f * amount;
    }
}

float Compressor::amountForThreshold (CompType type, float db) noexcept
{
    switch (type)
    {
        case CompType::opto: return juce::jlimit (0.0f, 1.0f, (4.0f - db) / 44.0f);
        case CompType::fet:  return juce::jlimit (0.0f, 1.0f, (2.0f - db) / 44.0f);
        case CompType::multi:
        default:             return juce::jlimit (0.0f, 1.0f, (-6.0f - db) / 34.0f);
    }
}

float Compressor::multiDepth (const Params& p) noexcept { return p.amount; }

UpDownCompressor::Params Compressor::bandParams (int band, const Params& p) noexcept
{
    UpDownCompressor::Params b;
    static constexpr float down[3][3]  = { { -32.0f, -30.0f, -38.0f }, { -28.0f, -27.0f, -34.0f }, { -24.0f, -30.0f, -32.0f } };   // [mode][band]
    static constexpr float up[3][3]    = { { -36.0f, -34.0f, -42.0f }, { -40.0f, -36.0f, -44.0f }, { -60.0f, -32.0f, -50.0f } };
    static constexpr float ratio[3][3] = { { 8.0f, 8.0f, 12.0f }, { 3.0f, 3.5f, 4.0f }, { 2.0f, 6.0f, 3.0f } };
    static constexpr float upR[3][3]   = { { 3.0f, 3.0f, 3.0f }, { 2.2f, 2.4f, 2.2f }, { 1.0f, 3.0f, 1.5f } };
    const int m = juce::jlimit (0, 2, p.mode);
    b.downThresholdDb = down[m][band];
    b.downRatio = ratio[m][band];
    b.upThresholdDb = up[m][band];
    b.upRatio = upR[m][band];
    b.kneeDb = 8.0f;
    b.maxUpwardGainDb = m == 0 ? 18.0f : 12.0f;
    b.upwardFloorDb = -66.0f;
    b.upwardFloorFadeDb = 16.0f;
    b.depth = multiDepth (p);
    b.rmsBlend = 0.4f;
    static constexpr float attacks[]  = { 14.0f, 7.0f, 3.0f };
    static constexpr float releases[] = { 180.0f, 130.0f, 100.0f };
    b.attackMs = attacks[band] * std::pow (2.0f, (p.attack - 0.5f) * 5.0f);
    b.releaseMs = releases[band] * std::pow (2.0f, (p.release - 0.5f) * 5.0f);
    return b;
}

float Compressor::staticGainDb (const Params& p, float level) noexcept
{
    if (p.type == CompType::multi) return UpDownCompressor::computeStaticGainDb (level, bandParams (1, p));
    const auto c = curveFor (p);
    return softKnee (level - c.threshold, c.knee, 1.0f / c.ratio - 1.0f);
}

float Compressor::makeUpDb (const Params& p) noexcept
{
    if (p.type == CompType::multi) return p.amount * (p.mode == 0 ? 4.0f : p.mode == 1 ? 3.0f : 2.5f);
    return -0.8f * staticGainDb (p, kNominal + 3.0f);
}

float Compressor::attackMs (const Params& p) noexcept
{
    if (p.type == CompType::multi) return bandParams (1, p).attackMs;
    return p.type == CompType::fet ? 0.15f * std::pow (80.0f, p.attack) : (p.limit ? 5.0f : 9.0f) * std::pow (2.0f, (p.attack - 0.5f) * 5.0f);
}

float Compressor::releaseMs (const Params& p) noexcept
{
    if (p.type == CompType::multi) return bandParams (1, p).releaseMs;
    return p.type == CompType::fet ? 35.0f * std::pow (20.0f, p.release) : 1300.0f * std::pow (2.0f, (p.release - 0.5f) * 4.0f);
}

//==============================================================================
void Compressor::prepare (double sampleRate, int maxBlock)
{
    fs = sampleRate;
    detectorCut.setType (OnePoleType::highPass);
    detectorCut.prepare (fs, 2);
    detectorCut.setCutoff (lastDetectorCut);
    for (auto* s : { &makeUp, &multiMakeUp, &output, &blend }) s->prepare (fs, 20.0);
    crossover.prepare (fs, maxBlock, 2);
    crossover.setNumBands (3);
    crossover.setSlope (Crossover::Slope::db24);
    crossover.setCrossoverFrequency (0, 220.0f);
    crossover.setCrossoverFrequency (1, 3200.0f);
    for (auto& b : bands) b.prepare (fs, maxBlock, 2);
    for (auto& b : bandBuffers) b.setSize (2, maxBlock);
    dry.setSize (2, maxBlock);
    framePeriod = juce::jmax (1, juce::roundToInt (fs * 0.004));
    history.setFrameRate (fs / framePeriod);
    reset();
}

void Compressor::reset() noexcept
{
    detectorCut.reset();
    crossover.reset();
    for (auto& b : bands) b.reset();
    square = peakEnv = fast = slow = gainDb = 0.0f;
    multiMix = 0.0f;
    frameCount = 0;
    frameIn = frameOut = frameGr = 0.0f;
    meterReductionDb = 0.0f;
}

void Compressor::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    const bool active = p.on && p.amount > 0.0005f;
    if (p.type != current) { current = p.type; fast = slow = juce::jmax (0.0f, -gainDb); }
    const bool multi = p.type == CompType::multi;
    makeUp.setTarget (active && ! multi ? makeUpDb (p) : 0.0f);
    multiMakeUp.setTarget (active && multi ? makeUpDb (p) : 0.0f);
    output.setTarget (p.on ? dbToGain (p.outputDb) : 1.0f);
    blend.setTarget (active ? p.mix : 1.0f);
    if (! juce::exactlyEqual (p.detectorCutHz, lastDetectorCut)) { lastDetectorCut = p.detectorCutHz; detectorCut.setCutoff (lastDetectorCut); }

    juce::AudioBuffer<float> io (x, nc, n);
    for (int c = 0; c < nc; ++c) frameIn = juce::jmax (frameIn, io.getMagnitude (c, 0, n));

    float deepest = 0.0f;
    if (p.type == CompType::multi || multiMix > 0.0f)
    {
        processMulti (io, n, p);
        if (p.type == CompType::multi)
            for (auto& b : bands)
                if (const float g = b.getGainChangeDb(); std::abs (g) > std::abs (deepest)) deepest = g;
        if (! active) deepest = 0.0f;
    }

    const bool single = active && p.type != CompType::multi;
    const auto curve = curveFor (p);
    const float slope = 1.0f / curve.ratio - 1.0f;
    const bool opto = p.type != CompType::fet;

    const float attack = attackMs (p), release = releaseMs (p);
    const float fetAttack  = onePoleCoeff (attack, fs), fetRelease = onePoleCoeff (release, fs);
    // opto: a quick stage and one that takes its time, with their proportions kept
    const float fastAttack = onePoleCoeff (attack, fs), fastRelease = onePoleCoeff (release * (60.0 / 1300.0), fs);
    const float slowAttack = onePoleCoeff (attack * (p.limit ? 52.0 : 260.0 / 9.0), fs), slowRelease = onePoleCoeff (release, fs);
    const float rms = onePoleCoeff (opto ? 6.0 : 1.2, fs), peakRelease = onePoleCoeff (opto ? 14.0 : 4.0, fs);
    const float glide = onePoleCoeff (0.25, fs);

    for (int i = 0; i < n; ++i)
    {
        float wanted = 0.0f;
        if (single)
        {
            float peak = 0.0f, power = 0.0f;
            for (int c = 0; c < nc; ++c)
            {
                const float d = detectorCut.processSample (c, x[c][i]);
                peak = juce::jmax (peak, std::abs (d));
                power = juce::jmax (power, d * d);
            }
            square += rms * (power - square);
            peakEnv = peak > peakEnv ? peak : peakEnv + peakRelease * (peak - peakEnv);
            // opto cells see the average, the FET mostly the peaks
            const float level = opto ? std::sqrt (square) * 1.2f : 0.35f * std::sqrt (square) * 1.4f + 0.65f * peakEnv;
            wanted = -softKnee (fastGainToDb (level) - curve.threshold, curve.knee, slope);
        }
        if (opto)
        {
            fast += (wanted > fast ? fastAttack : fastRelease) * (wanted - fast);
            slow += (wanted > slow ? slowAttack : slowRelease) * (wanted - slow);
        }
        else
        {
            fast += (wanted > fast ? fetAttack : fetRelease) * (wanted - fast);
            slow = 0.0f;
        }
        const float reduction = opto ? 0.5f * fast + 0.5f * juce::jmax (fast, slow) : fast;
        gainDb += glide * (-reduction - gainDb);
        if (gainDb > -1.0e-4f) gainDb = 0.0f;
        deepest = juce::jmin (deepest, gainDb);

        const float total = gainDb + makeUp.getNext(), out = output.getNext();
        const float wet = juce::exactlyEqual (total, 0.0f) ? 1.0f : fastDbToGain (total);
        // Multi has blended its bands already
        const float plain = multi ? 0.0f : 1.0f - blend.getNext();
        const float g = out * (wet + plain * (1.0f - wet));
        if (! juce::exactlyEqual (g, 1.0f)) for (int c = 0; c < nc; ++c) x[c][i] *= g;
    }

    for (int c = 0; c < nc; ++c) frameOut = juce::jmax (frameOut, io.getMagnitude (c, 0, n));
    frameGr = st::LevelHistory::strongerGain (frameGr, deepest);
    frameCount += n;
    if (frameCount >= framePeriod)
    {
        history.push ({ gainToDb (frameIn), gainToDb (frameOut), frameGr, gainToDb (frameIn) });
        frameCount = 0;
        frameIn = frameOut = frameGr = 0.0f;
    }
    meterReductionDb = deepest;
}

void Compressor::processMulti (juce::AudioBuffer<float>& io, int n, const Params& p) noexcept
{
    const int nc = io.getNumChannels();
    const bool active = p.on && p.type == CompType::multi && p.amount > 0.0005f;
    const float goal = active ? 1.0f : 0.0f;
    const float step = 1.0f / (float) (fs * 0.02);

    for (int c = 0; c < 2; ++c) dry.copyFrom (c, 0, io, juce::jmin (c, nc - 1), 0, n);
    juce::AudioBuffer<float> in (dry.getArrayOfWritePointers(), 2, n);
    crossover.process (in, bandBuffers.data(), n);
    // the uncompressed voice with the phase of the bands, for Mix
    for (int c = 0; c < nc; ++c)
        for (int i = 0; i < n; ++i) dry.setSample (c, i, bandBuffers[0].getSample (c, i) + bandBuffers[1].getSample (c, i) + bandBuffers[2].getSample (c, i));
    for (int b = 0; b < 3; ++b)
    {
        juce::AudioBuffer<float> band (bandBuffers[(size_t) b].getArrayOfWritePointers(), 2, n);
        bands[(size_t) b].setParams (bandParams (b, p));
        bands[(size_t) b].process (band, n);
    }
    for (int i = 0; i < n; ++i)
    {
        multiMix = goal > multiMix ? juce::jmin (goal, multiMix + step) : juce::jmax (goal, multiMix - step);
        const float lift = multiMakeUp.getNext(), g = juce::exactlyEqual (lift, 0.0f) ? 1.0f : fastDbToGain (lift), part = p.type == CompType::multi ? blend.getNext() : blend.getCurrent();
        for (int c = 0; c < nc; ++c)
        {
            const float squeezed = g * (bandBuffers[0].getSample (c, i) + bandBuffers[1].getSample (c, i) + bandBuffers[2].getSample (c, i)), plain = dry.getSample (c, i);
            const float wet = plain + part * (squeezed - plain);
            auto& y = io.getWritePointer (c)[i];
            y += multiMix * (wet - y);
        }
    }
}

} // namespace stvox
