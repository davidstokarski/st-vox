#include "Saturation.h"
#include "Blocks.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    constexpr float kMaxDriveDb = 30.0f;
    constexpr int kSteps = 32;

    float raw (SatType type, float u) noexcept
    {
        switch (type)
        {
            case SatType::tape: return std::tanh (u);
            case SatType::tube:
            {
                constexpr float bias = 0.42f;
                const float t = 0.39693043f;                     // tanh (bias)
                return (std::tanh (0.85f * u + bias) - t) / (0.85f * (1.0f - t * t));
            }
            case SatType::digital:
            default:
            {
                const float a = std::abs (u);
                if (a <= 0.8f) return u;
                const float y = a >= 1.2f ? 1.0f : a - (a - 0.8f) * (a - 0.8f) / 0.8f;    // short knee, then flat
                return u < 0.0f ? -y : y;
            }
        }
    }

    /** raw (type, x[i]) for a block. */
    void shapeBlock (SatType type, float* x, int n) noexcept
    {
        switch (type)
        {
            case SatType::tape:
                for (int i = 0; i < n; ++i) x[i] = quickTanh (x[i]);
                break;
            case SatType::tube:
            {
                constexpr float bias = 0.42f;
                const float t = 0.39693043f;
                for (int i = 0; i < n; ++i) x[i] = (quickTanh (0.85f * x[i] + bias) - t) / (0.85f * (1.0f - t * t));
                break;
            }
            case SatType::digital:
            default:
                for (int i = 0; i < n; ++i)
                {
                    const float u = x[i], a = std::abs (u);
                    const float bent = a - (a - 0.8f) * (a - 0.8f) / 0.8f, y = a >= 1.2f ? 1.0f : bent;
                    const float over = u < 0.0f ? -y : y;
                    x[i] = a <= 0.8f ? u : over;
                }
                break;
        }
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
    // tape: the highs hit the curve harder and come back by the same amount
    for (auto& f : emphasis)   { f.setType (OnePoleType::highPass); f.prepare (high, 1); f.setCutoff (3500.0); }
    for (auto& f : deEmphasis) { f.setType (OnePoleType::highPass); f.prepare (high, 1); f.setCutoff (3500.0 / 1.7); }
    for (auto& f : dc) f.prepare (high, 1, 8.0);
    for (auto* s : { &mix, &drive, &tube, &output }) s->prepare (fs, 15.0);
    engaged.prepare (fs, 8.0);
    wet.setSize (2, maxBlock);
    lastSplit = 0.0f;
    reset();
}

void Saturation::reset() noexcept
{
    oversampler.reset();
    clean.reset();
    for (auto* a : { &split, &emphasis, &deEmphasis }) for (auto& f : *a) f.reset();
    for (auto& f : dc) f.reset();
    for (auto* s : { &mix, &drive, &tube, &output, &engaged }) s->setCurrentAndTarget (s->getTarget());
    type = nextType;
    typeFade = 1.0f;
}

void Saturation::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    mix.setTarget (p.on ? p.mix : 0.0f);
    drive.setTarget (p.drive);
    tube.setTarget (p.tube);
    output.setTarget (p.on ? dbToGain (p.outputDb) : 1.0f);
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
        for (int c = 0; c < nc; ++c) wet.copyFrom (c, 0, x[c], n);
        if (nc == 1) wet.clear (1, 0, n);
        const juce::dsp::AudioBlock<const float> in (wet.getArrayOfReadPointers(), 2, (size_t) n);
        auto up = oversampler.processUp (in);
        constexpr int factor = 1 << kFactorIndex;

        const auto& table = compensation();
        const float mix0 = mix.getCurrent(), drive0 = drive.getCurrent(), tube0 = tube.getCurrent();
        const float mix1 = mix.skip (n), drive1 = drive.skip (n), tube1 = tube.skip (n);
        const int total = n * factor;
        // a new type fades in through silence of the effect, not of the voice
        const float fade0 = typeFade;
        if (type != nextType) { typeFade = juce::jmax (0.0f, typeFade - (float) n / (float) (fs * 0.006)); }
        else typeFade = juce::jmin (1.0f, typeFade + (float) n / (float) (fs * 0.006));
        const float m0 = mix0 * fade0, m1 = mix1 * typeFade;
        const float g0 = dbToGain (kMaxDriveDb * drive0), g1 = dbToGain (kMaxDriveDb * drive1);
        const float c0 = table.at (type, drive0), c1 = table.at (type, drive1);

        jassert (n <= kBlock);
        alignas (16) float ramp[kBlock * factor], u[kBlock * factor], low[kBlock * factor], side[kBlock * factor];
        for (int i = 0; i < total; ++i) ramp[i] = (float) (i + 1) / (float) total;
        const int tubes = tube0 > 0.0f || tube1 > 0.0f ? (tube1 > 0.0f ? total : total - 1) : 0;            // samples with any of it
        const int mixed = m0 > 0.0f || m1 > 0.0f ? (m1 > 0.0f ? total : total - 1) : 0;
        for (int c = 0; c < nc; ++c)
        {
            float* d = up.getChannelPointer ((size_t) c);
            if (tubes > 0)
            {
                for (int i = 0; i < tubes; ++i)
                {
                    const float t = tube0 + ramp[i] * (tube1 - tube0);
                    const float push = 1.0f + 3.0f * t;                                   // up to +12 dB into the tube
                    u[i] = d[i] * push;
                }
                shapeBlock (SatType::tube, u, tubes);
                dc[(size_t) c].process (u, tubes, 0);
                for (int i = 0; i < tubes; ++i)
                {
                    const float t = tube0 + ramp[i] * (tube1 - tube0);
                    d[i] += t * (u[i] / (1.0f + 1.9f * t) - d[i]);
                }
            }
            if (mixed > 0)
            {
                std::copy_n (d, mixed, u);
                if (splitting)
                {
                    std::copy_n (d, mixed, low);
                    split[(size_t) c].process (low, mixed, 0);
                    for (int i = 0; i < mixed; ++i) u[i] = d[i] - low[i];
                }
                else std::fill_n (low, mixed, 0.0f);
                if (type == SatType::tape)
                {
                    std::copy_n (u, mixed, side);
                    emphasis[(size_t) c].process (side, mixed, 0);
                    for (int i = 0; i < mixed; ++i) u[i] += 0.7f * side[i];
                }
                for (int i = 0; i < mixed; ++i) u[i] *= g0 + ramp[i] * (g1 - g0);
                shapeBlock (type, u, mixed);
                for (int i = 0; i < mixed; ++i) u[i] *= c0 + ramp[i] * (c1 - c0);
                if (type == SatType::tape)
                {
                    std::copy_n (u, mixed, side);
                    deEmphasis[(size_t) c].process (side, mixed, 0);
                    for (int i = 0; i < mixed; ++i) u[i] -= (0.7f / 1.7f) * side[i];
                }
                for (int i = 0; i < mixed; ++i)
                {
                    const float m = m0 + ramp[i] * (m1 - m0);
                    d[i] += m * (low[i] + u[i] - d[i]);
                }
            }
        }
        juce::dsp::AudioBlock<float> out (wet.getArrayOfWritePointers(), 2, (size_t) n);
        oversampler.processDown (out);
        if (type != nextType && typeFade <= 0.0f)
        {
            type = nextType;
            for (auto* a : { &split, &emphasis, &deEmphasis }) for (auto& f : *a) f.reset();
        }
    }
    else { type = nextType; typeFade = 1.0f; mix.skip (n); drive.skip (n); tube.skip (n); }

    for (int c = 0; c < nc; ++c) clean.processChannel (c, x[c], n);
    clean.advance (n);
    if (run)
    {
        Row e;
        engaged.fillRamp (e, n);
        for (int c = 0; c < nc; ++c)
        {
            const float* w = wet.getReadPointer (c);
            float* y = x[c];
            for (int i = 0; i < n; ++i) y[i] = y[i] + e[i] * (w[i] - y[i]);
        }
    }
    else engaged.skip (n);
    applyGain (output, x, nc, n);
}

} // namespace stvox
