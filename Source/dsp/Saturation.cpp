#include "Saturation.h"
#include "Blocks.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    constexpr float kMaxDriveDb = 30.0f;
    constexpr int kSteps = 32;

    using analog::Colour;
    constexpr Colour::Kind kindOf (SatType type) noexcept { return type == SatType::tube ? Colour::Kind::tube : Colour::Kind::tape; }

    float raw (SatType type, float u) noexcept
    {
        if (type != SatType::digital) return Colour::shape (kindOf (type), u);
        const float a = std::abs (u);
        if (a <= 0.8f) return u;
        const float y = a >= 1.2f ? 1.0f : a - (a - 0.8f) * (a - 0.8f) / 0.8f;    // short knee, then flat
        return u < 0.0f ? -y : y;
    }

    /** raw (digital, x[i]) for a block (4-wide SIMD). */
    void clipBlock (float* x, int n) noexcept
    {
        int i = 0;
        const Float4 v08 = four (0.8f), v12 = four (1.2f), vInv08 = four (1.25f), vOne = four (1.0f), vZero = four (0.0f);
        for (; i + 4 <= n; i += 4)
        {
            const Float4 u = load4 (x + i);
            const Float4 a = magnitude (u);
            const Float4 d = a - v08;
            const Float4 bent = a - (d * d) * vInv08;
            const Float4 y = ifLarger (a, v12, vOne, bent);
            const Float4 over = ifLarger (vZero, u, -y, y);
            store4 (x + i, ifLarger (a, v08, over, u));
        }
        for (; i < n; ++i) x[i] = raw (SatType::digital, x[i]);
    }

    /** Gain that gives a voice-like signal at -18 dBFS its loudness back, per type and drive. */
    struct Compensation
    {
        std::array<std::array<float, kSteps + 1>, 3> gain {};
        Compensation()
        {
            // a rich tone with syllables: peaks and valleys like a sung line
            constexpr int n = 12000;
            std::vector<float> x ((size_t) n);
            double power = 0.0;
            for (int i = 0; i < n; ++i)
            {
                const double t = i / 24000.0;
                double s = 0.0;
                for (int h = 1; h <= 12; ++h) s += std::sin (kTwoPi * 220.0 * h * t + h * h * 0.7) / (double) h;
                s *= 0.35 + 0.65 * std::pow (std::sin (kPi * 4.0 * t), 2.0);
                x[(size_t) i] = (float) s;
                power += s * s;
            }
            const float scale = 0.1259f / (float) std::sqrt (power / n);
            for (auto& v : x) v *= scale;
            for (int t = 0; t < 3; ++t)
                for (int d = 0; d <= kSteps; ++d)
                {
                    const float g = dbToGain (kMaxDriveDb * (float) d / kSteps);
                    double in = 0.0, out = 0.0, mean = 0.0;
                    for (auto v : x) mean += raw ((SatType) t, v * g);
                    mean /= n;
                    for (auto v : x) { const double y = raw ((SatType) t, v * g) - mean; in += (double) v * v; out += y * y; }
                    gain[(size_t) t][(size_t) d] = (float) std::sqrt (in / out);
                }
        }
        float at (SatType type, float drive) const noexcept
        {
            const float p = juce::jlimit (0.0f, 1.0f, drive) * kSteps;
            const int i = juce::jmin (kSteps - 1, (int) p);
            const auto& g = gain[(size_t) type];
            return g[(size_t) i] + (p - (float) i) * (g[(size_t) i + 1] - g[(size_t) i]);
        }
    };
    const Compensation& compensation() { static const Compensation c; return c; }
}

float Saturation::shape (SatType t, float d, float x) noexcept
{
    return raw (t, x * dbToGain (kMaxDriveDb * d)) * compensation().at (t, d);
}

void Saturation::prepare (double sampleRate, int maxBlock)
{
    compensation();
    fs = sampleRate;
    oversampler.prepare (fs, maxBlock, 2, kFactorIndex);
    oversampler.setFactorIndex (kFactorIndex);
    latency = oversampler.getLatencySamples();
    clean.prepare (2, latency);
    clean.setDelay (latency);
    const double high = fs * (1 << kFactorIndex);
    for (auto& f : split) { f.setType (OnePoleType::lowPass); f.prepare (high, 1); }
    for (auto* set : { &colour, &tubeColour }) for (auto& f : *set) f.prepare (high);
    for (auto* set : { &dc, &driveDc }) for (auto& f : *set) f.prepare (high, 1, 8.0);
    for (auto* s : { &mix, &drive, &tube, &output }) s->prepare (fs, 15.0);
    engaged.prepare (fs, 8.0);
    wet.setSize (2, maxBlock);
    lastSplit = 0.0f;
    invTypeFade = 1.0f / (float) (fs * 0.006);
    lastOutputDb = 1.0e9f;
    lastDrive0 = -1.0f;
    reset();
}

void Saturation::reset() noexcept
{
    oversampler.reset();
    clean.reset();
    for (auto& f : split) f.reset();
    for (auto* set : { &dc, &driveDc }) for (auto& f : *set) f.reset();
    colourRuns = tubeRuns = false;
    for (auto* s : { &mix, &drive, &tube, &output, &engaged }) s->setCurrentAndTarget (s->getTarget());
    type = nextType;
    typeFade = 1.0f;
}

void Saturation::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    mix.setTarget (p.on ? p.mix : 0.0f);
    drive.setTarget (p.drive);
    tube.setTarget (p.tube);
    if (! juce::exactlyEqual (p.outputDb, lastOutputDb))
    {
        lastOutputDb = p.outputDb;
        cachedOutputGain = dbToGain (p.outputDb);
    }
    output.setTarget (p.on ? cachedOutputGain : 1.0f);
    const bool needed = (p.on && p.mix > 0.0005f) || p.tube > 0.0005f || mix.getCurrent() > 0.0005f || tube.getCurrent() > 0.0005f;
    engaged.setTarget (needed ? 1.0f : 0.0f);
    nextType = p.type;

    const bool run = needed || engaged.getCurrent() > 0.0f;
    if (run)
    {
        if (! juce::exactlyEqual (p.lowCut, lastSplit))
        {
            lastSplit = p.lowCut;
            for (auto& f : split) f.setCutoff (lastSplit);
        }
        const bool splitting = lastSplit > 20.5f;
        // Pass ONLY nc channels directly (cuts mono oversampling CPU in half!)
        const float* const inPtrs[2] { x[0], nc > 1 ? x[1] : x[0] };
        const juce::dsp::AudioBlock<const float> in (inPtrs, (size_t) nc, (size_t) n);
        auto up = oversampler.processUp (in);
        constexpr int factor = 1 << kFactorIndex;

        const auto& table = compensation();
        const float mix0 = mix.getCurrent(), drive0 = drive.getCurrent(), tube0 = tube.getCurrent();
        const float mix1 = mix.skip (n), drive1 = drive.skip (n), tube1 = tube.skip (n);
        const int total = n * factor;
        // a new type fades in through silence of the effect, not of the voice
        const float fade0 = typeFade;
        if (type != nextType) { typeFade = juce::jmax (0.0f, typeFade - (float) n * invTypeFade); }
        else typeFade = juce::jmin (1.0f, typeFade + (float) n * invTypeFade);
        const float m0 = mix0 * fade0, m1 = mix1 * typeFade;
        const bool steadyTube  = juce::exactlyEqual (tube0, tube1);
        const bool steadyDrive = juce::exactlyEqual (drive0, drive1);
        const bool steadyMix   = juce::exactlyEqual (m0, m1);

        float g0, g1;
        if (steadyDrive)
        {
            if (! juce::exactlyEqual (drive0, lastDrive0))
            {
                lastDrive0 = drive0;
                cachedDriveGain = dbToGain (kMaxDriveDb * drive0);
            }
            g0 = g1 = cachedDriveGain;
        }
        else
        {
            g0 = dbToGain (kMaxDriveDb * drive0);
            g1 = dbToGain (kMaxDriveDb * drive1);
        }
        const float c0 = table.at (type, drive0);
        const float c1 = steadyDrive ? c0 : table.at (type, drive1);

        jassert (n <= kBlock);
        alignas (16) float ramp[kBlock * factor], u[kBlock * factor], low[kBlock * factor];
        if (! steadyTube || ! steadyDrive || ! steadyMix)
        {
            const float invTotal = 1.0f / (float) total;
            for (int i = 0; i < total; ++i) ramp[i] = (float) (i + 1) * invTotal;
        }
        const int tubes = tube0 > 0.0f || tube1 > 0.0f ? (tube1 > 0.0f ? total : total - 1) : 0;
        const int mixed = m0 > 0.0f || m1 > 0.0f ? (m1 > 0.0f ? total : total - 1) : 0;
        if (tubes > 0 && ! tubeRuns) for (auto& f : tubeColour) f.reset (Colour::Kind::tube);
        if (mixed > 0 && ! colourRuns)
        {
            for (auto& f : colour) f.reset (kindOf (type));
            for (auto& f : driveDc) f.reset();
        }
        tubeRuns = tubes > 0;
        colourRuns = mixed > 0;
        for (int c = 0; c < nc; ++c)
        {
            float* d = up.getChannelPointer ((size_t) c);
            if (tubes > 0)
            {
                if (steadyTube)
                {
                    const float push = 1.0f + 3.0f * tube0;
                    const Float4 vPush = four (push);
                    int i = 0;
                    for (; i + 4 <= tubes; i += 4) store4 (u + i, load4 (d + i) * vPush);
                    for (; i < tubes; ++i) u[i] = d[i] * push;
                }
                else
                {
                    for (int i = 0; i < tubes; ++i)
                    {
                        const float t = tube0 + ramp[i] * (tube1 - tube0);
                        u[i] = d[i] * (1.0f + 3.0f * t);
                    }
                }
                tubeColour[(size_t) c].process (Colour::Kind::tube, u, tubes);
                dc[(size_t) c].process (u, tubes, 0);
                if (steadyTube)
                {
                    const float t = tube0, invDen = 1.0f / (1.0f + 1.9f * t);
                    const Float4 vT = four (t), vInv = four (invDen);
                    int i = 0;
                    for (; i + 4 <= tubes; i += 4)
                    {
                        const Float4 vd = load4 (d + i);
                        store4 (d + i, vd + vT * (load4 (u + i) * vInv - vd));
                    }
                    for (; i < tubes; ++i) d[i] += t * (u[i] * invDen - d[i]);
                }
                else
                {
                    for (int i = 0; i < tubes; ++i)
                    {
                        const float t = tube0 + ramp[i] * (tube1 - tube0);
                        d[i] += t * (u[i] / (1.0f + 1.9f * t) - d[i]);
                    }
                }
            }
            if (mixed > 0)
            {
                if (splitting)
                {
                    std::copy_n (d, mixed, low);
                    split[(size_t) c].process (low, mixed, 0);
                    int i = 0;
                    for (; i + 4 <= mixed; i += 4) store4 (u + i, load4 (d + i) - load4 (low + i));
                    for (; i < mixed; ++i) u[i] = d[i] - low[i];
                }
                else std::copy_n (d, mixed, u);

                if (steadyDrive)
                {
                    const Float4 vg = four (g0);
                    int i = 0;
                    for (; i + 4 <= mixed; i += 4) store4 (u + i, load4 (u + i) * vg);
                    for (; i < mixed; ++i) u[i] *= g0;
                }
                else
                    for (int i = 0; i < mixed; ++i) u[i] *= g0 + ramp[i] * (g1 - g0);

                if (type == SatType::digital) clipBlock (u, mixed);
                else                          colour[(size_t) c].process (kindOf (type), u, mixed);
                if (type == SatType::tube) driveDc[(size_t) c].process (u, mixed, 0);      // an uneven curve moves the rest position

                if (steadyDrive)
                {
                    const Float4 vc = four (c0);
                    int i = 0;
                    for (; i + 4 <= mixed; i += 4) store4 (u + i, load4 (u + i) * vc);
                    for (; i < mixed; ++i) u[i] *= c0;
                }
                else
                    for (int i = 0; i < mixed; ++i) u[i] *= c0 + ramp[i] * (c1 - c0);

                if (steadyMix)
                {
                    if (juce::exactlyEqual (m0, 1.0f))
                    {
                        if (splitting)
                        {
                            int i = 0;
                            for (; i + 4 <= mixed; i += 4) store4 (d + i, load4 (low + i) + load4 (u + i));
                            for (; i < mixed; ++i) d[i] = low[i] + u[i];
                        }
                        else std::copy_n (u, mixed, d);
                    }
                    else
                    {
                        const Float4 vm = four (m0);
                        int i = 0;
                        if (splitting)
                        {
                            for (; i + 4 <= mixed; i += 4)
                            {
                                const Float4 vd = load4 (d + i);
                                store4 (d + i, vd + vm * (load4 (low + i) + load4 (u + i) - vd));
                            }
                            for (; i < mixed; ++i) d[i] += m0 * (low[i] + u[i] - d[i]);
                        }
                        else
                        {
                            for (; i + 4 <= mixed; i += 4)
                            {
                                const Float4 vd = load4 (d + i);
                                store4 (d + i, vd + vm * (load4 (u + i) - vd));
                            }
                            for (; i < mixed; ++i) d[i] += m0 * (u[i] - d[i]);
                        }
                    }
                }
                else
                {
                    if (splitting)
                        for (int i = 0; i < mixed; ++i) d[i] += (m0 + ramp[i] * (m1 - m0)) * (low[i] + u[i] - d[i]);
                    else
                        for (int i = 0; i < mixed; ++i) d[i] += (m0 + ramp[i] * (m1 - m0)) * (u[i] - d[i]);
                }
            }
        }
        juce::dsp::AudioBlock<float> out (wet.getArrayOfWritePointers(), (size_t) nc, (size_t) n);
        oversampler.processDown (out);
        if (type != nextType && typeFade <= 0.0f)
        {
            type = nextType;
            for (auto& f : split) f.reset();
            colourRuns = false;
        }
    }
    else { colourRuns = tubeRuns = false; type = nextType; typeFade = 1.0f; mix.skip (n); drive.skip (n); tube.skip (n); }

    for (int c = 0; c < nc; ++c) clean.processChannel (c, x[c], n);
    clean.advance (n);
    if (run)
    {
        if (! engaged.isSmoothing())
        {
            const float e = engaged.getCurrent();
            if (juce::exactlyEqual (e, 1.0f))
                for (int c = 0; c < nc; ++c) std::copy_n (wet.getReadPointer (c), n, x[c]);
            else if (e > 0.0f)
            {
                const Float4 ve = four (e);
                for (int c = 0; c < nc; ++c)
                {
                    const float* w = wet.getReadPointer (c);
                    float* y = x[c];
                    int i = 0;
                    for (; i + 4 <= n; i += 4)
                    {
                        const Float4 vy = load4 (y + i);
                        store4 (y + i, vy + ve * (load4 (w + i) - vy));
                    }
                    for (; i < n; ++i) y[i] = y[i] + e * (w[i] - y[i]);
                }
            }
        }
        else
        {
            Row e;
            engaged.fillRamp (e, n);
            for (int c = 0; c < nc; ++c)
            {
                const float* w = wet.getReadPointer (c);
                float* y = x[c];
                int i = 0;
                for (; i + 4 <= n; i += 4)
                {
                    const Float4 vy = load4 (y + i);
                    store4 (y + i, vy + load4 (e.v + i) * (load4 (w + i) - vy));
                }
                for (; i < n; ++i) y[i] = y[i] + e[i] * (w[i] - y[i]);
            }
        }
    }
    else engaged.skip (n);
    applyGain (output, x, nc, n);
}

} // namespace stvox
