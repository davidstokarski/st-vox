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
    glideCoeff       = onePoleCoeff (0.25, fs);
    optoRmsCoeff     = onePoleCoeff (6.0, fs);
    fetRmsCoeff      = onePoleCoeff (1.2, fs);
    optoPeakRelCoeff = onePoleCoeff (14.0, fs);
    fetPeakRelCoeff  = onePoleCoeff (4.0, fs);
    multiStep        = 1.0f / (float) (fs * 0.02);
    lastOutputDb     = 1.0e9f;
    ballisticsValid  = false;
    multiParamsValid = false;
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
    ballisticsValid = false;
    multiParamsValid = false;
}

void Compressor::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    const bool active = p.on && p.amount > 0.0005f;
    if (p.type != current) { current = p.type; fast = slow = juce::jmax (0.0f, -gainDb); }
    const bool multi = p.type == CompType::multi;
    makeUp.setTarget (active && ! multi ? makeUpDb (p) : 0.0f);
    multiMakeUp.setTarget (active && multi ? makeUpDb (p) : 0.0f);
    if (! juce::exactlyEqual (p.outputDb, lastOutputDb))
    {
        lastOutputDb = p.outputDb;
        cachedOutputGain = dbToGain (p.outputDb);
    }
    output.setTarget (p.on ? cachedOutputGain : 1.0f);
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

        if (! ballisticsValid || p.type != cachedBalType || p.limit != cachedBalLimit
            || ! juce::exactlyEqual (p.attack, cachedBalAttack) || ! juce::exactlyEqual (p.release, cachedBalRelease))
        {
            ballisticsValid = true;
            cachedBalType = p.type;
            cachedBalLimit = p.limit;
            cachedBalAttack = p.attack;
            cachedBalRelease = p.release;
            const float attack = attackMs (p), release = releaseMs (p);
            cachedFetAttack   = onePoleCoeff (attack, fs);
            cachedFetRelease  = onePoleCoeff (release, fs);
            cachedFastAttack  = cachedFetAttack;
            cachedFastRelease = onePoleCoeff (release * (60.0 / 1300.0), fs);
            cachedSlowAttack  = onePoleCoeff (attack * (p.limit ? 52.0 : 260.0 / 9.0), fs);
            cachedSlowRelease = cachedFetRelease;
        }
        const float fetAttack = cachedFetAttack, fetRelease = cachedFetRelease;
        const float fastAttack = cachedFastAttack, fastRelease = cachedFastRelease;
        const float slowAttack = cachedSlowAttack, slowRelease = cachedSlowRelease;
        const float glide = glideCoeff;
        float quick = fast, lazy = slow, g = gainDb;
        if (opto)
        {
            for (int i = 0; i < n; ++i)
            {
                const float w = wanted[i];
                quick += (w > quick ? fastAttack : fastRelease) * (w - quick);
                lazy += (w > lazy ? slowAttack : slowRelease) * (w - lazy);
                const float reduction = 0.5f * quick + 0.5f * juce::jmax (quick, lazy);
                g += glide * (-reduction - g);
                if (g > -1.0e-4f) g = 0.0f;
                gains[i] = g;
            }
        }
        else
        {
            for (int i = 0; i < n; ++i)
            {
                const float w = wanted[i];
                quick += (w > quick ? fetAttack : fetRelease) * (w - quick);
                g += glide * (-quick - g);
                if (g > -1.0e-4f) g = 0.0f;
                gains[i] = g;
            }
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
    const float rms = opto ? optoRmsCoeff : fetRmsCoeff;
    const float peakRelease = opto ? optoPeakRelCoeff : fetPeakRelCoeff;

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
    const float edge = curve.knee * 0.5f, invTwice = 1.0f / (2.0f * curve.knee);
    const Float4 vThr = four (curve.threshold), vEdge = four (edge), vNegEdge = four (-edge);
    const Float4 vSlope = four (slope), vSlopeInv2 = four (slope * invTwice);
    const Float4 vFloor = four (kMinusInfDb), vMinPos = four (1.0e-18f), vZero = four (0.0f);
    int i = 0;
    if (opto)
    {
        const Float4 v12 = four (1.2f);
        for (; i + 4 <= n; i += 4)
        {
            const Float4 w = squareRoot (load4 (squares.v + i)) * v12;
            const Float4 db = ifLarger (w, vMinPos, larger (vFloor, quickGainToDb (larger (w, vMinPos))), vFloor);
            const Float4 over = db - vThr;
            const Float4 t = over + vEdge;
            const Float4 bent = (t * t) * vSlopeInv2;
            const Float4 straight = over * vSlope;
            const Float4 res = ifLarger (vNegEdge, over, vZero, ifLarger (over, vEdge, straight, bent));
            store4 (wanted + i, -res);
        }
    }
    else
    {
        const Float4 vRmsS = four (0.35f * 1.4f), vPkS = four (0.65f);
        for (; i + 4 <= n; i += 4)
        {
            const Float4 w = squareRoot (load4 (squares.v + i)) * vRmsS + load4 (held.v + i) * vPkS;
            const Float4 db = ifLarger (w, vMinPos, larger (vFloor, quickGainToDb (larger (w, vMinPos))), vFloor);
            const Float4 over = db - vThr;
            const Float4 t = over + vEdge;
            const Float4 bent = (t * t) * vSlopeInv2;
            const Float4 straight = over * vSlope;
            const Float4 res = ifLarger (vNegEdge, over, vZero, ifLarger (over, vEdge, straight, bent));
            store4 (wanted + i, -res);
        }
    }
    for (; i < n; ++i)
    {
        const float w = opto ? std::sqrt (squares[i]) * 1.2f : 0.35f * std::sqrt (squares[i]) * 1.4f + 0.65f * held[i];
        const float over = fastGainToDb (w) - curve.threshold;
        const float t = over + edge;
        const float bent = slope * t * t * invTwice, straight = over * slope;
        wanted[i] = -(over <= -edge ? 0.0f : over >= edge ? straight : bent);
    }
}

/** The gain of the compressor, its make-up, the blend with the untouched voice and the output level. */
void Compressor::applyGains (float* const* x, int nc, int n, const float* db, bool multi) noexcept
{
    Row gains;
    const bool muSmooth = makeUp.isSmoothing();
    if (muSmooth)
        makeUp.fillRamp (gains, n);
    else
    {
        const float mu = makeUp.getCurrent();
        const Float4 vMu = four (mu);
        int i = 0;
        for (; i + 4 <= n; i += 4) store4 (gains.v + i, vMu);
        for (; i < n; ++i) gains[i] = mu;
    }

    {
        const Float4 vOne = four (1.0f), vEps = four (1.0e-20f);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Float4 total = load4 (db + i) + load4 (gains.v + i);
            const Float4 wet = quickDbToGain (total);
            store4 (gains.v + i, ifLarger (magnitude (total), vEps, wet, vOne));
        }
        for (; i < n; ++i)
        {
            const float total = db[i] + gains[i];
            gains[i] = juce::exactlyEqual (total, 0.0f) ? 1.0f : fastDbToGain (total);
        }
    }

    if (! multi)                        // Multi has blended its bands already
    {
        if (blend.isSmoothing())
        {
            Row part;
            blend.fillRamp (part, n);
            const Float4 vOne = four (1.0f);
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 vg = load4 (gains.v + i);
                const Float4 plain = vOne - load4 (part.v + i);
                store4 (gains.v + i, vg + plain * (vOne - vg));
            }
            for (; i < n; ++i) gains[i] = gains[i] + (1.0f - part[i]) * (1.0f - gains[i]);
        }
        else
        {
            const float b = blend.getCurrent();
            if (! juce::exactlyEqual (b, 1.0f))
            {
                const float plain = 1.0f - b;
                const Float4 vP = four (plain), vOne = four (1.0f);
                int i = 0;
                for (; i + 4 <= n; i += 4)
                {
                    const Float4 vg = load4 (gains.v + i);
                    store4 (gains.v + i, vg + vP * (vOne - vg));
                }
                for (; i < n; ++i) gains[i] = gains[i] + plain * (1.0f - gains[i]);
            }
        }
    }

    if (output.isSmoothing())
    {
        Row level;
        output.fillRamp (level, n);
        int i = 0;
        for (; i + 4 <= n; i += 4) store4 (gains.v + i, load4 (level.v + i) * load4 (gains.v + i));
        for (; i < n; ++i) gains[i] *= level[i];
    }
    else
    {
        const float lv = output.getCurrent();
        if (! juce::exactlyEqual (lv, 1.0f))
        {
            const Float4 vLv = four (lv);
            int i = 0;
            for (; i + 4 <= n; i += 4) store4 (gains.v + i, vLv * load4 (gains.v + i));
            for (; i < n; ++i) gains[i] *= lv;
        }
    }
    for (int c = 0; c < nc; ++c) juce::FloatVectorOperations::multiply (x[c], gains, n);
}

void Compressor::processMulti (juce::AudioBuffer<float>& io, int n, const Params& p) noexcept
{
    const int nc = io.getNumChannels();
    const bool active = p.on && p.type == CompType::multi && p.amount > 0.0005f;
    const float goal = active ? 1.0f : 0.0f;
    const float step = multiStep;

    // Pass ONLY nc channels directly (cuts mono crossover + 3-band UpDownCompressor CPU in half!)
    crossover.process (io, bandBuffers.data(), n);
    auto addUp = [&] (int c, float* out)
    {
        const float* a = bandBuffers[0].getReadPointer (c);
        const float* b = bandBuffers[1].getReadPointer (c);
        const float* d = bandBuffers[2].getReadPointer (c);
        int i = 0;
        for (; i + 4 <= n; i += 4) store4 (out + i, load4 (a + i) + load4 (b + i) + load4 (d + i));
        for (; i < n; ++i) out[i] = a[i] + b[i] + d[i];
    };
    // the uncompressed voice with the phase of the bands, for Mix
    for (int c = 0; c < nc; ++c) addUp (c, dry.getWritePointer (c));

    const bool paramsChanged = ! multiParamsValid || p.mode != cachedMultiMode
                            || ! juce::exactlyEqual (p.amount, cachedMultiAmount)
                            || ! juce::exactlyEqual (p.attack, cachedMultiAttack)
                            || ! juce::exactlyEqual (p.release, cachedMultiRelease);
    if (paramsChanged)
    {
        multiParamsValid = true;
        cachedMultiMode = p.mode;
        cachedMultiAmount = p.amount;
        cachedMultiAttack = p.attack;
        cachedMultiRelease = p.release;
    }
    for (int b = 0; b < 3; ++b)
    {
        juce::AudioBuffer<float> band (bandBuffers[(size_t) b].getArrayOfWritePointers(), nc, n);
        if (paramsChanged) bands[(size_t) b].setParams (bandParams (b, p));
        bands[(size_t) b].process (band, n);
    }

    Row mixes, lifts, parts;
    const bool steadyMix = juce::exactlyEqual (multiMix, goal);
    if (! steadyMix)
        for (int i = 0; i < n; ++i)
        {
            multiMix = goal > multiMix ? juce::jmin (goal, multiMix + step) : juce::jmax (goal, multiMix - step);
            mixes[i] = multiMix;
        }

    const bool steadyLift = ! multiMakeUp.isSmoothing();
    float liftConst = 1.0f;
    if (steadyLift)
    {
        const float ldb = multiMakeUp.getCurrent();
        liftConst = juce::exactlyEqual (ldb, 0.0f) ? 1.0f : fastDbToGain (ldb);
    }
    else
    {
        multiMakeUp.fillRamp (lifts, n);
        const Float4 vOne = four (1.0f), vEps = four (1.0e-20f);
        int i = 0;
        for (; i + 4 <= n; i += 4)
        {
            const Float4 v = load4 (lifts.v + i);
            store4 (lifts.v + i, ifLarger (magnitude (v), vEps, quickDbToGain (v), vOne));
        }
        for (; i < n; ++i)
            lifts[i] = juce::exactlyEqual (lifts[i], 0.0f) ? 1.0f : fastDbToGain (lifts[i]);
    }

    const bool steadyPart = p.type != CompType::multi || ! blend.isSmoothing();
    const float partConst = blend.getCurrent();
    if (! steadyPart) blend.fillRamp (parts, n);

    for (int c = 0; c < nc; ++c)
    {
        Row sum;
        addUp (c, sum);
        const float* plain = dry.getReadPointer (c);
        float* y = io.getWritePointer (c);
        if (steadyMix && steadyLift && steadyPart)
        {
            const float m = multiMix;
            const Float4 vLift = four (liftConst), vPart = four (partConst), vMix = four (m);
            int i = 0;
            if (juce::exactlyEqual (m, 1.0f) && juce::exactlyEqual (partConst, 1.0f))
            {
                for (; i + 4 <= n; i += 4) store4 (y + i, vLift * load4 (sum.v + i));
                for (; i < n; ++i) y[i] = liftConst * sum[i];
            }
            else if (juce::exactlyEqual (m, 1.0f))
            {
                for (; i + 4 <= n; i += 4)
                {
                    const Float4 vp = load4 (plain + i);
                    store4 (y + i, vp + vPart * (vLift * load4 (sum.v + i) - vp));
                }
                for (; i < n; ++i) y[i] = plain[i] + partConst * (liftConst * sum[i] - plain[i]);
            }
            else
            {
                for (; i + 4 <= n; i += 4)
                {
                    const Float4 vp = load4 (plain + i);
                    const Float4 wet = vp + vPart * (vLift * load4 (sum.v + i) - vp);
                    const Float4 vy = load4 (y + i);
                    store4 (y + i, vy + vMix * (wet - vy));
                }
                for (; i < n; ++i)
                {
                    const float wet = plain[i] + partConst * (liftConst * sum[i] - plain[i]);
                    y[i] += m * (wet - y[i]);
                }
            }
        }
        else
        {
            for (int i = 0; i < n; ++i)
            {
                const float l = steadyLift ? liftConst : lifts[i];
                const float pt = steadyPart ? partConst : parts[i];
                const float m = steadyMix ? multiMix : mixes[i];
                const float wet = plain[i] + pt * (l * sum[i] - plain[i]);
                y[i] += m * (wet - y[i]);
            }
        }
    }
}

} // namespace stvox
