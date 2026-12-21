#include "Dynamics.h"
#include "Blocks.h"

namespace stvox
{

using namespace st::dsp;

//==============================================================================
// Gate
//==============================================================================
void Gate::prepare (double sampleRate)
{
    fs = sampleRate;
    detectorCut.setType (OnePoleType::highPass);
    detectorCut.prepare (fs, 2);
    detectorCut.setCutoff (90.0);
    attack = onePoleCoeff (0.7, fs);
    envAttack = onePoleCoeff (0.4, fs);
    envRelease = onePoleCoeff (25.0, fs);
    framePeriod = juce::jmax (1, juce::roundToInt (fs * 0.004));
    history.setFrameRate (fs / framePeriod);
    reset();
}

void Gate::reset() noexcept
{
    detectorCut.reset();
    envelope = 0.0f;
    gain = 1.0f;
    open = true;
    held = 0;
    frameCount = 0;
    frameIn = frameOut = frameGain = 0.0f;
}

void Gate::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    jassert (n <= kBlock);
    const bool active = p.on && p.openDb > -89.9f;
    if (! juce::exactlyEqual (cachedFs, fs) || ! juce::exactlyEqual (cachedOpenDb, p.openDb) || ! juce::exactlyEqual (cachedCloseDb, p.closeDb)
        || ! juce::exactlyEqual (cachedDepthDb, p.depthDb) || ! juce::exactlyEqual (cachedReleaseMs, p.releaseMs))
    {
        cachedFs = fs; cachedOpenDb = p.openDb; cachedCloseDb = p.closeDb; cachedDepthDb = p.depthDb; cachedReleaseMs = p.releaseMs;
        cachedOpenAt = dbToGain (p.openDb);
        cachedCloseAt = dbToGain (juce::jmin (p.closeDb, p.openDb));
        cachedShut = p.depthDb >= limits::gateFull - 0.05f ? 0.0f : dbToGain (-p.depthDb);
        cachedRelease = onePoleCoeff (p.releaseMs, fs);
    }
    const float openAt = cachedOpenAt, closeAt = cachedCloseAt;
    const int hold = juce::roundToInt (p.holdMs * 0.001 * fs);
    const float shut = cachedShut;
    release = cachedRelease;

    Row key[2], peak, level, envelopes;
    float* const keys[2] { key[0], key[1] };
    for (int c = 0; c < nc; ++c) std::copy_n (x[c], n, keys[c]);
    if (nc > 1) detectorCut.process (keys[0], keys[1], n);
    else        detectorCut.process (keys[0], n, 0);
    loudest (keys, nc, n, peak);
    loudest (x, nc, n, level);
    float softest = 1.0e9f;
    for (int i = 0; i < n; ++i)
    {
        envelope += (peak[i] > envelope ? envAttack : envRelease) * (peak[i] - envelope);
        envelopes[i] = envelope;
        softest = juce::jmin (softest, envelope);
    }
    // wide open all through the block, as a gate mostly is
    const bool still = open && gain >= 1.0f && (! active || softest >= closeAt);

    for (int start = 0; start < n;)
    {
        const int m = juce::jmin (n - start, framePeriod - frameCount);
        if (still)
        {
            held = hold;
            const float loud = highest (level + start, m);
            frameIn = juce::jmax (frameIn, loud);
            frameOut = juce::jmax (frameOut, loud);
            frameGain = juce::jmax (frameGain, 1.0f);
        }
        else
        {
            Row gains;
            for (int i = 0; i < m; ++i)
            {
                const float e = envelopes[start + i];
                if (! active) { open = true; held = hold; }
                else if (e >= openAt) { open = true; held = hold; }
                else if (open && e < closeAt) { if (held > 0) --held; else open = false; }
                else if (open) held = hold;

                const float goal = open ? 1.0f : shut;
                gain += (goal > gain ? attack : release) * (goal - gain);
                if (gain < 1.0e-5f) gain = 0.0f;
                if (gain > 0.99999f) gain = 1.0f;
                gains[i] = gain;
            }
            frameIn = juce::jmax (frameIn, highest (level + start, m));
            frameGain = juce::jmax (frameGain, highest (gains, m));
            juce::FloatVectorOperations::multiply (level + start, gains, m);
            frameOut = juce::jmax (frameOut, highest (level + start, m));
            for (int c = 0; c < nc; ++c) juce::FloatVectorOperations::multiply (x[c] + start, gains, m);
        }
        start += m;
        frameCount += m;
        if (frameCount >= framePeriod)
        {
            history.push ({ gainToDb (frameIn), gainToDb (frameOut), gainToDb (frameGain, -60.0f), open ? 0.0f : -1.0f });
            frameCount = 0;
            frameIn = frameOut = frameGain = 0.0f;
        }
    }
    meterOpen = open;
    meterGain = gain;
    meterLevelDb = gainToDb (envelope);
}

//==============================================================================
// DeEsser
//==============================================================================
float DeEsser::maxReductionDb (int intensity) noexcept
{
    static constexpr float most[] = { 8.0f, 14.0f, 22.0f };
    return most[juce::jlimit (0, 2, intensity)];
}

void DeEsser::prepare (double sampleRate)
{
    fs = sampleRate;
    for (auto* f : { &bandLow, &bandHigh, &bell }) f->prepare (fs, 2);
    framePeriod = juce::jmax (1, juce::roundToInt (fs * 0.004));
    history.setFrameRate (fs / framePeriod);
    lastLow = lastHigh = 0.0f;
    reset();
}

void DeEsser::reset() noexcept
{
    for (auto* f : { &bandLow, &bandHigh, &bell }) f->reset();
    bandEnv = fullEnv = reduction = 0.0f;
    applied = 100.0f;                        // forces a new design
    sinceDesign = 0;
    frameCount = 0;
    frameBand = frameFull = frameReduction = 0.0f;
}

void DeEsser::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    jassert (n <= kBlock);
    const float low = juce::jlimit (500.0f, (float) (fs * 0.4), p.lowHz);
    const float high = juce::jlimit (low * 1.1f, (float) (fs * 0.46), p.highHz);
    if (! juce::exactlyEqual (low, lastLow) || ! juce::exactlyEqual (high, lastHigh))
    {
        lastLow = low;
        lastHigh = high;
        bandLow.setParameters (SvfMode::highPass, low, 0.7071);
        bandHigh.setParameters (SvfMode::lowPass, high, 0.7071);
        shelf = high > 14000.0f || high > fs * 0.4;
        applied = 100.0f;
    }

    static constexpr float slopes[] = { 0.55f, 0.85f, 1.3f };
    const float slope = slopes[juce::jlimit (0, 2, p.intensity)];
    const float most = maxReductionDb (p.intensity) * juce::jmin (1.0f, p.amount * 3.0f);
    const float threshold = thresholdDb (p.amount);
    const bool active = p.on && p.amount > 0.0005f;

    if (! juce::exactlyEqual (coeffFs, fs))
    {
        coeffFs = fs;
        averageCoeff = onePoleCoeff (3.5, fs); gainAttackCoeff = onePoleCoeff (1.2, fs); gainReleaseCoeff = onePoleCoeff (28.0, fs);
    }
    const float average = averageCoeff;                     // both levels with the same ballistics: their ratio is what counts
    const float gainAttack = gainAttackCoeff, gainRelease = gainReleaseCoeff;

    Row band[2], bandPeak, fullPeak, bandEnvs, fullEnvs, reductions;
    float* const bands[2] { band[0], band[1] };
    for (int c = 0; c < nc; ++c) std::copy_n (x[c], n, bands[c]);
    if (nc > 1) { bandLow.process (bands[0], bands[1], n); bandHigh.process (bands[0], bands[1], n); }
    else        { bandLow.process (bands[0], n, 0);        bandHigh.process (bands[0], n, 0); }
    loudest (bands, nc, n, bandPeak);
    loudest (x, nc, n, fullPeak);
    for (int i = 0; i < n; ++i)
    {
        bandEnv += average * (bandPeak[i] * bandPeak[i] - bandEnv);
        fullEnv += average * (fullPeak[i] * fullPeak[i] - fullEnv);
        bandEnvs[i] = bandEnv;
        fullEnvs[i] = fullEnv;
    }

    const bool still = ! active && reduction <= 0.0f;
    if (still) std::fill_n (reductions.v, n, 0.0f);
    else
    {
        Row wanted;
        for (int i = 0; i < n; ++i)
        {
            const float ratio = 0.5f * (fastGainToDb (bandEnvs[i]) - fastGainToDb (juce::jmax (fullEnvs[i], 1.0e-12f)));
            const float w = juce::jlimit (0.0f, most, slope * (ratio - threshold));
            wanted[i] = active && bandEnvs[i] > 1.0e-6f ? w : 0.0f;           // below -60 dB there is nothing to tame
        }
        for (int i = 0; i < n; ++i)
        {
            reduction += (wanted[i] > reduction ? gainAttack : gainRelease) * (wanted[i] - reduction);
            if (reduction < 1.0e-4f) reduction = 0.0f;
            reductions[i] = reduction;
        }
    }

    // the bell follows every 16 samples
    for (int start = 0; start < n;)
    {
        if (sinceDesign <= 1)
        {
            sinceDesign = 17;
            if (std::abs (reductions[start] - applied) > 0.02f)
            {
                applied = reductions[start];
                const double centre = std::sqrt ((double) low * high);
                const double octaves = std::log2 ((double) high / low);
                const double q = 1.0 / (2.0 * std::sinh (0.34657 * juce::jmax (0.5, octaves)));
                if (shelf) bell.setParameters (SvfMode::highShelf, low * 1.05, 0.8, -applied);
                else       bell.setParameters (SvfMode::bell, centre, q, -applied);
            }
        }
        const int m = juce::jmin (n - start, sinceDesign - 1);
        if (nc > 1) bell.process (x[0] + start, x[1] + start, m);
        else        bell.process (x[0] + start, m, 0);
        sinceDesign -= m;
        start += m;
    }
    if (p.on && p.listen) for (int c = 0; c < nc; ++c) std::copy_n (bands[c], n, x[c]);

    for (int start = 0; start < n;)
    {
        const int m = juce::jmin (n - start, framePeriod - frameCount);
        frameBand = juce::jmax (frameBand, highest (bandPeak + start, m));
        frameFull = juce::jmax (frameFull, highest (fullPeak + start, m));
        frameReduction = juce::jmax (frameReduction, highest (reductions + start, m));
        start += m;
        frameCount += m;
        if (frameCount >= framePeriod)
        {
            history.push ({ gainToDb (frameFull), gainToDb (frameBand), -frameReduction, 0.5f * (gainToDb (bandEnvs[start - 1], -200.0f) - gainToDb (fullEnvs[start - 1], -200.0f)) });
            frameCount = 0;
            frameBand = frameFull = frameReduction = 0.0f;
        }
    }
    meterReductionDb = -highest (reductions, n);
}

//==============================================================================
// Limiter
//==============================================================================
void Limiter::prepare (double sampleRate)
{
    fs = sampleRate;
    lookahead = juce::jmax (8, juce::roundToInt (fs * 0.001));
    for (auto& d : delay) d.assign ((size_t) lookahead, 0.0f);
    wanted.assign ((size_t) (lookahead + 2), 1.0f);
    queue.assign ((size_t) (lookahead + 2), 0);
    box.assign ((size_t) lookahead, 1.0f);
    releaseCoeff = onePoleCoeff (70.0, fs);
    reset();
}

void Limiter::reset() noexcept
{
    for (auto& d : delay) std::fill (d.begin(), d.end(), 0.0f);
    std::fill (wanted.begin(), wanted.end(), 1.0f);
    std::fill (box.begin(), box.end(), 1.0f);
    boxSum = (double) lookahead;
    queueHead = queueSize = 0;
    released = 1.0f;
    pos = slot = resting = 0;
    meterReductionDb = 0.0f;
}

void Limiter::process (float* const* x, int nc, int n, bool on, float ceilingDb) noexcept
{
    jassert (n <= kBlock);
    if (! juce::exactlyEqual (cachedCeilingDb, ceilingDb)) { cachedCeilingDb = ceilingDb; cachedCeiling = dbToGain (ceilingDb); }
    const float ceiling = cachedCeiling;
    const int size = (int) wanted.size();
    Row peaks;
    loudest (x, nc, n, peaks);
    const bool loud = on && highest (peaks, n) > ceiling;

    if (! loud && resting >= size && (float) (boxSum / lookahead) >= 1.0f)
    {
        // nothing to hold down, now or in the look-ahead: only the delay is left
        slot = (slot + n) % size;
        queueHead = 0;
        queueSize = 1;
        queue[0] = slot == 0 ? size - 1 : slot - 1;
        for (int start = 0; start < n;)
        {
            const int m = juce::jmin (n - start, lookahead - pos);
            for (int c = 0; c < nc; ++c) std::swap_ranges (x[c] + start, x[c] + start + m, delay[(size_t) c].data() + pos);
            start += m;
            pos = pos + m == lookahead ? 0 : pos + m;
        }
        meterReductionDb = fastGainToDb (1.0f);
        return;
    }

    Row gains;
    float lowest = 1.0f;
    for (int i = 0; i < n; ++i)
    {
        const float need = on && peaks[i] > ceiling ? ceiling / peaks[i] : 1.0f;

        // sliding minimum over the look-ahead (monotonic queue of positions)
        const auto wrap = [size] (int k) { return k >= size ? k - size : k; };
        wanted[(size_t) slot] = need;
        while (queueSize > 0 && wanted[(size_t) queue[(size_t) wrap (queueHead + queueSize - 1)]] >= need) --queueSize;
        queue[(size_t) wrap (queueHead + queueSize)] = slot;
        ++queueSize;
        slot = wrap (slot + 1);                       // also the position that drops out of the look-ahead now
        if (queue[(size_t) queueHead] == slot) { queueHead = wrap (queueHead + 1); --queueSize; }
        const float minimum = wanted[(size_t) queue[(size_t) queueHead]];

        released = minimum < released ? minimum : released + releaseCoeff * (minimum - released);
        if (minimum >= 1.0f && released > 0.999999f) released = 1.0f;
        resting = released >= 1.0f ? resting + 1 : 0;
        boxSum += (double) released - box[(size_t) pos];
        box[(size_t) pos] = released;
        const float gain = juce::jmin (1.0f, (float) (boxSum / lookahead));
        lowest = juce::jmin (lowest, gain);
        gains[i] = gain;

        for (int c = 0; c < nc; ++c) std::swap (x[c][i], delay[(size_t) c][(size_t) pos]);
        pos = pos + 1 == lookahead ? 0 : pos + 1;
    }
    resting = juce::jmin (resting, 1 << 20);
    if (lowest < 1.0f)
        for (int c = 0; c < nc; ++c)
            for (int i = 0; i < n; ++i)
            {
                const float y = x[c][i] * gains[i], held = on ? juce::jlimit (-ceiling, ceiling, y) : y;
                x[c][i] = gains[i] < 1.0f ? held : x[c][i];
            }
    meterReductionDb = fastGainToDb (lowest);
}

} // namespace stvox
