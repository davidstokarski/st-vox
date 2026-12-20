#include "Compressor.h"
#include "Blocks.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    constexpr float kNothing = 1.0e-7f;       // dB: an envelope that has died away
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

    jassert (n <= kBlock);
    for (int c = 0; c < nc; ++c) frameIn = juce::jmax (frameIn, peakOf (x[c], n));

    float deepest = 0.0f;
    if (multi || multiMix > 0.0f)
    {
        juce::AudioBuffer<float> io (x, nc, n);
        processMulti (io, n, p);
        if (multi)
            for (auto& b : bands)
                if (const float g = b.getGainChangeDb(); std::abs (g) > std::abs (deepest)) deepest = g;
        if (! active) deepest = 0.0f;
    }

    const bool single = active && ! multi;
    const bool opto = p.type != CompType::fet;
    if (! single && fast < kNothing && slow < kNothing && juce::exactlyEqual (gainDb, 0.0f))
    {
        // at rest: only make-up that is still on its way and the output level
        if (makeUp.isSmoothing() || ! juce::exactlyEqual (makeUp.getCurrent(), 0.0f) || blend.isSmoothing())
        {
            Row none;
            std::fill_n (none.v, n, 0.0f);
            applyGains (x, nc, n, none, multi);
        }
        else applyGain (output, x, nc, n);
        // the envelopes of the detector stay as they are, as they do in the loop below
    }
    else
    {
        Row wanted, gains;
        if (single) detect (x, nc, n, p, wanted);
        else        std::fill_n (wanted.v, n, 0.0f);

        const float attack = attackMs (p), release = releaseMs (p);
        const float fetAttack  = onePoleCoeff (attack, fs), fetRelease = onePoleCoeff (release, fs);
        // opto: a quick stage and one that takes its time, with their proportions kept
        const float fastAttack = onePoleCoeff (attack, fs), fastRelease = onePoleCoeff (release * (60.0 / 1300.0), fs);
        const float slowAttack = onePoleCoeff (attack * (p.limit ? 52.0 : 260.0 / 9.0), fs), slowRelease = onePoleCoeff (release, fs);
        const float glide = onePoleCoeff (0.25, fs);
        float quick = fast, lazy = slow, g = gainDb;
        for (int i = 0; i < n; ++i)
        {
            const float w = wanted[i];
            float reduction;
            if (opto)
            {
                quick += (w > quick ? fastAttack : fastRelease) * (w - quick);
                lazy += (w > lazy ? slowAttack : slowRelease) * (w - lazy);
                reduction = 0.5f * quick + 0.5f * juce::jmax (quick, lazy);
            }
            else
            {
                quick += (w > quick ? fetAttack : fetRelease) * (w - quick);
                reduction = quick;
            }
            g += glide * (-reduction - g);
            if (g > -1.0e-4f) g = 0.0f;
            gains[i] = g;
        }
        fast = quick;
        slow = opto ? lazy : 0.0f;
        gainDb = g;
        deepest = juce::jmin (deepest, -highest (gains, n));
        applyGains (x, nc, n, gains, multi);
    }

    for (int c = 0; c < nc; ++c) frameOut = juce::jmax (frameOut, peakOf (x[c], n));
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

/** Opto and FET: the reduction the static curve wants, dB, sample by sample. */
void Compressor::detect (const float* const* x, int nc, int n, const Params& p, float* wanted) noexcept
{
    const auto curve = curveFor (p);
    const float slope = 1.0f / curve.ratio - 1.0f;
    const bool opto = p.type != CompType::fet;
    const float rms = onePoleCoeff (opto ? 6.0 : 1.2, fs), peakRelease = onePoleCoeff (opto ? 14.0 : 4.0, fs);

    Row key[2], peaks, squares, held;
    float* const keys[2] { key[0], key[1] };
    for (int c = 0; c < nc; ++c) std::copy_n (x[c], n, keys[c]);
    if (nc > 1) detectorCut.process (keys[0], keys[1], n);
    else        detectorCut.process (keys[0], n, 0);
    loudest (keys, nc, n, peaks);
    for (int i = 0; i < n; ++i)
    {
        const float peak = peaks[i], power = peak * peak;
        square += rms * (power - square);
        peakEnv = peak > peakEnv ? peak : peakEnv + peakRelease * (peak - peakEnv);
        squares[i] = square;
        held[i] = peakEnv;
    }
    // opto cells see the average, the FET mostly the peaks
    if (opto) for (int i = 0; i < n; ++i) wanted[i] = std::sqrt (squares[i]) * 1.2f;
    else      for (int i = 0; i < n; ++i) wanted[i] = 0.35f * std::sqrt (squares[i]) * 1.4f + 0.65f * held[i];
    const float edge = curve.knee * 0.5f, twice = 2.0f * curve.knee;
    for (int i = 0; i < n; ++i)
    {
        const float over = fastGainToDb (wanted[i]) - curve.threshold;
        const float t = over + edge;
        const float bent = slope * t * t / twice, straight = over * slope;
        wanted[i] = -(over <= -edge ? 0.0f : over >= edge ? straight : bent);
    }
}

/** The gain of the compressor, its make-up, the blend with the untouched voice and the output level. */
void Compressor::applyGains (float* const* x, int nc, int n, const float* db, bool multi) noexcept
{
    Row gains, part, level;
    makeUp.fillRamp (gains, n);
    for (int i = 0; i < n; ++i)
    {
        const float total = db[i] + gains[i];
        const float wet = fastDbToGain (total);
        gains[i] = juce::exactlyEqual (total, 0.0f) ? 1.0f : wet;
    }
    if (! multi)                        // Multi has blended its bands already
    {
        blend.fillRamp (part, n);
        for (int i = 0; i < n; ++i)
        {
            const float plain = 1.0f - part[i];
            gains[i] = gains[i] + plain * (1.0f - gains[i]);
        }
    }
    else for (int i = 0; i < n; ++i) gains[i] = gains[i] + 0.0f * (1.0f - gains[i]);
    output.fillRamp (level, n);
    for (int i = 0; i < n; ++i) gains[i] = level[i] * gains[i];
    for (int c = 0; c < nc; ++c) juce::FloatVectorOperations::multiply (x[c], gains, n);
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
    auto addUp = [&] (int c, float* out)
    {
        const float* a = bandBuffers[0].getReadPointer (c);
        const float* b = bandBuffers[1].getReadPointer (c);
        const float* d = bandBuffers[2].getReadPointer (c);
        Row total;
        for (int i = 0; i < n; ++i) total[i] = a[i] + b[i] + d[i];
        std::copy_n (total.v, n, out);
    };
    // the uncompressed voice with the phase of the bands, for Mix
    for (int c = 0; c < nc; ++c) addUp (c, dry.getWritePointer (c));
    for (int b = 0; b < 3; ++b)
    {
        juce::AudioBuffer<float> band (bandBuffers[(size_t) b].getArrayOfWritePointers(), 2, n);
        bands[(size_t) b].setParams (bandParams (b, p));
        bands[(size_t) b].process (band, n);
    }

    Row mixes, lifts, parts;
    for (int i = 0; i < n; ++i)
    {
        multiMix = goal > multiMix ? juce::jmin (goal, multiMix + step) : juce::jmax (goal, multiMix - step);
        mixes[i] = multiMix;
    }
    multiMakeUp.fillRamp (lifts, n);
    for (int i = 0; i < n; ++i)
    {
        const float g = fastDbToGain (lifts[i]);
        lifts[i] = juce::exactlyEqual (lifts[i], 0.0f) ? 1.0f : g;
    }
    if (p.type == CompType::multi) blend.fillRamp (parts, n);
    else std::fill_n (parts.v, n, blend.getCurrent());
    for (int c = 0; c < nc; ++c)
    {
        Row sum, plain;
        addUp (c, sum);
        std::copy_n (dry.getReadPointer (c), n, plain.v);
        float* y = io.getWritePointer (c);
        for (int i = 0; i < n; ++i)
        {
            const float squeezed = lifts[i] * sum[i];
            const float wet = plain[i] + parts[i] * (squeezed - plain[i]);
            sum[i] = wet;
        }
        for (int i = 0; i < n; ++i) y[i] += mixes[i] * (sum[i] - y[i]);
    }
}

} // namespace stvox
