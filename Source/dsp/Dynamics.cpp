#include "Dynamics.h"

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
    const bool active = p.on && p.openDb > -89.9f;
    const float openAt = dbToGain (p.openDb), closeAt = dbToGain (juce::jmin (p.closeDb, p.openDb));
    const int hold = juce::roundToInt (p.holdMs * 0.001 * fs);
    const float shut = p.depthDb >= limits::gateFull - 0.05f ? 0.0f : dbToGain (-p.depthDb);
    release = onePoleCoeff (p.releaseMs, fs);

    for (int i = 0; i < n; ++i)
    {
        float peak = 0.0f, level = 0.0f;
        for (int c = 0; c < nc; ++c)
        {
            level = juce::jmax (level, std::abs (x[c][i]));
            peak = juce::jmax (peak, std::abs (detectorCut.processSample (c, x[c][i])));
        }
        envelope += (peak > envelope ? envAttack : envRelease) * (peak - envelope);
        if (! active) { open = true; held = hold; }
        else if (envelope >= openAt) { open = true; held = hold; }
        else if (open && envelope < closeAt) { if (held > 0) --held; else open = false; }
        else if (open) held = hold;

        const float goal = open ? 1.0f : shut;
        gain += (goal > gain ? attack : release) * (goal - gain);
        if (gain < 1.0e-5f) gain = 0.0f;
        if (gain > 0.99999f) gain = 1.0f;
        if (gain < 1.0f) for (int c = 0; c < nc; ++c) x[c][i] *= gain;

        frameIn = juce::jmax (frameIn, level);
        frameOut = juce::jmax (frameOut, level * gain);
        frameGain = juce::jmax (frameGain, gain);
        if (++frameCount >= framePeriod)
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

    const float average = onePoleCoeff (3.5, fs);            // both levels with the same ballistics: their ratio is what counts
    const float gainAttack = onePoleCoeff (1.2, fs), gainRelease = onePoleCoeff (28.0, fs);
    float deepest = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        float band[2] {}, bandPeak = 0.0f, fullPeak = 0.0f;
        for (int c = 0; c < nc; ++c)
        {
            band[c] = bandHigh.processSample (c, bandLow.processSample (c, x[c][i]));
            bandPeak = juce::jmax (bandPeak, std::abs (band[c]));
            fullPeak = juce::jmax (fullPeak, std::abs (x[c][i]));
        }
        bandEnv += average * (bandPeak * bandPeak - bandEnv);
        fullEnv += average * (fullPeak * fullPeak - fullEnv);

        float wanted = 0.0f;
        if (active && bandEnv > 1.0e-6f)                    // below -60 dB there is nothing to tame
        {
            const float ratio = 0.5f * (fastGainToDb (bandEnv) - fastGainToDb (juce::jmax (fullEnv, 1.0e-12f)));
            wanted = juce::jlimit (0.0f, most, slope * (ratio - threshold));
        }
        reduction += (wanted > reduction ? gainAttack : gainRelease) * (wanted - reduction);
        if (reduction < 1.0e-4f) reduction = 0.0f;

        if (--sinceDesign <= 0)
        {
            sinceDesign = 16;
            if (std::abs (reduction - applied) > 0.02f)
            {
                applied = reduction;
                const double centre = std::sqrt ((double) low * high);
                const double octaves = std::log2 ((double) high / low);
                const double q = 1.0 / (2.0 * std::sinh (0.34657 * juce::jmax (0.5, octaves)));
                if (shelf) bell.setParameters (SvfMode::highShelf, low * 1.05, 0.8, -applied);
                else       bell.setParameters (SvfMode::bell, centre, q, -applied);
            }
        }
        for (int c = 0; c < nc; ++c)
        {
            const float y = bell.processSample (c, x[c][i]);
            x[c][i] = p.on && p.listen ? band[c] : y;
        }

        deepest = juce::jmax (deepest, reduction);
        frameBand = juce::jmax (frameBand, bandPeak);
        frameFull = juce::jmax (frameFull, fullPeak);
        frameReduction = juce::jmax (frameReduction, reduction);
        if (++frameCount >= framePeriod)
        {
            history.push ({ gainToDb (frameFull), gainToDb (frameBand), -frameReduction, 0.5f * (gainToDb (bandEnv, -200.0f) - gainToDb (fullEnv, -200.0f)) });
            frameCount = 0;
            frameBand = frameFull = frameReduction = 0.0f;
        }
    }
    meterReductionDb = -deepest;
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
    pos = 0;
    time = 0;
    meterReductionDb = 0.0f;
}

void Limiter::process (float* const* x, int nc, int n, bool on, float ceilingDb) noexcept
{
    const float ceiling = dbToGain (ceilingDb);
    const int size = (int) wanted.size();
    float lowest = 1.0f;
    for (int i = 0; i < n; ++i)
    {
        float peak = 0.0f;
        for (int c = 0; c < nc; ++c) peak = juce::jmax (peak, std::abs (x[c][i]));
        const float need = on && peak > ceiling ? ceiling / peak : 1.0f;

        // sliding minimum over the look-ahead (monotonic queue of positions)
        const auto slot = (int) (time % size);
        wanted[(size_t) slot] = need;
        while (queueSize > 0 && wanted[(size_t) queue[(size_t) ((queueHead + queueSize - 1) % size)]] >= need) --queueSize;
        queue[(size_t) ((queueHead + queueSize) % size)] = slot;
        ++queueSize;
        const auto expired = (int) ((time - lookahead - 1 + size) % size);
        if (time > lookahead && queue[(size_t) queueHead] == expired) { queueHead = (queueHead + 1) % size; --queueSize; }
        const float minimum = wanted[(size_t) queue[(size_t) queueHead]];

        released = minimum < released ? minimum : released + releaseCoeff * (minimum - released);
        if (minimum >= 1.0f && released > 0.999999f) released = 1.0f;
        boxSum += (double) released - box[(size_t) pos];
        box[(size_t) pos] = released;
        const float gain = juce::jmin (1.0f, (float) (boxSum / lookahead));
        lowest = juce::jmin (lowest, gain);

        for (int c = 0; c < nc; ++c)
        {
            const float y = delay[(size_t) c][(size_t) pos];
            delay[(size_t) c][(size_t) pos] = x[c][i];
            x[c][i] = gain < 1.0f ? (on ? juce::jlimit (-ceiling, ceiling, y * gain) : y * gain) : y;
        }
        pos = pos + 1 == lookahead ? 0 : pos + 1;
        ++time;
    }
    meterReductionDb = fastGainToDb (lowest);
}

} // namespace stvox
