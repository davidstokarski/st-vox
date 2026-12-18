#include "Effects.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    inline float sine (double phase) noexcept { return (float) std::sin (kTwoPi * phase); }
    inline void turn (double& phase, double step) noexcept { phase += step; if (phase >= 1.0) phase -= std::floor (phase); }
    /** Level of an effect's switch: fades so that turning it on or off never clicks. */
    inline float fadeTo (float level, bool on, double seconds, double fs) noexcept
    {
        const float step = (float) (1.0 / (seconds * fs));
        return on ? juce::jmin (1.0f, level + step) : juce::jmax (0.0f, level - step);
    }
}

void EchoLine::prepare (int maximum)
{
    const int size = juce::nextPowerOfTwo (maximum + 8);
    for (auto& d : data) d.assign ((size_t) size, 0.0f);
    mask = size - 1;
    pos = 0;
}

void EchoLine::reset() noexcept { for (auto& d : data) std::fill (d.begin(), d.end(), 0.0f); }

//==============================================================================
void Ducker::process (const float* keyL, const float* keyR, float* l, float* r, int n, float amount) noexcept
{
    const float attack = onePoleCoeff (6.0, fs), release = onePoleCoeff (190.0, fs), smooth = onePoleCoeff (12.0, fs);
    for (int i = 0; i < n; ++i)
    {
        const float key = juce::jmax (std::abs (keyL[i]), std::abs (keyR[i]));
        envelope += (key > envelope ? attack : release) * (key - envelope);
        const float db = fastGainToDb (envelope, -100.0f);
        const float x = juce::jlimit (0.0f, 1.0f, (db + 46.0f) / 28.0f);              // -46 dB: free, -18 dB: fully ducked
        const float goal = amount > 0.0f ? fastDbToGain (-24.0f * amount * x * x * (3.0f - 2.0f * x)) : 1.0f;
        gain += smooth * (goal - gain);
        l[i] *= gain;
        r[i] *= gain;
    }
    meterGain = gain;
}

//==============================================================================
// Delay
//==============================================================================
void VocalDelay::prepare (double sampleRate)
{
    fs = sampleRate;
    line.prepare ((int) (fs * (kMaxSeconds + 0.1)));
    for (auto* pair : { &low, &high }) for (auto& f : *pair) f.prepare (2);
    for (auto& f : wear) { f.setType (OnePoleType::lowPass); f.prepare (fs, 1); }
    static constexpr double ms[2][3] = { { 7.3, 11.9, 19.1 }, { 8.7, 13.7, 17.3 } };
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 3; ++i)
            diffusers[(size_t) c][(size_t) i].line.assign ((size_t) juce::roundToInt (fs * ms[c][i] * 0.001), 0.0f);
    lastLow = lastHigh = -1.0f;
    timeL = timeR = 0.0f;
    reset();
}

void VocalDelay::reset() noexcept
{
    line.reset();
    for (auto* pair : { &low, &high }) for (auto& f : *pair) f.reset();
    for (auto& f : wear) f.reset();
    for (auto& ch : diffusers) for (auto& a : ch) std::fill (a.line.begin(), a.line.end(), 0.0f);
    level = diffused = 0.0f;
    timeL = timeR = 0.0f;
}

void VocalDelay::process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params& p) noexcept
{
    if (! p.on && level <= 0.0f)
    {
        if (timeL > 0.0f) reset();
        std::fill_n (outL, n, 0.0f);
        std::fill_n (outR, n, 0.0f);
        return;
    }
    if (! juce::exactlyEqual (p.lowCut, lastLow))
    {
        lastLow = p.lowCut;
        low[0].setParameters (BiquadType::highPass, fs, lastLow, 0.7071);
    }
    if (! juce::exactlyEqual (p.highCut, lastHigh))
    {
        lastHigh = p.highCut;
        high[0].setParameters (BiquadType::lowPass, fs, juce::jmin ((double) lastHigh, fs * 0.45), 0.6);
    }
    if (level <= 0.0f || type != p.type)
    {
        if (level <= 0.0f) type = p.type;
        for (auto& f : wear) f.setCutoff (p.type == DelayType::tape ? 7000.0 : p.type == DelayType::analog ? 5200.0 : juce::jmin (18000.0, fs * 0.45));
    }

    const float goalL = juce::jlimit (0.001f, kMaxSeconds, p.secondsL) * (float) fs;
    const float goalR = juce::jlimit (0.001f, kMaxSeconds, p.type == DelayType::dual ? p.secondsR : p.secondsL) * (float) fs;
    if (timeL <= 0.0f) { timeL = goalL; timeR = goalR; feedback = p.feedback; width = p.width; }
    const float glide = onePoleCoeff (p.type == DelayType::tape ? 140.0 : 70.0, fs), quick = onePoleCoeff (20.0, fs);
    const bool coloured = type == DelayType::analog || type == DelayType::tape;
    const float push = dbToGain (18.0f * p.drive), pull = 1.0f / std::pow (push, 0.8f);
    const float warm = juce::jmin (1.0f, p.drive * 4.0f);              // the clean types fade their drive in
    const bool smear = p.diffusion > 0.0005f;
    const float depth = p.mod * (float) fs * (type == DelayType::tape ? 0.0016f : 0.0024f);
    const int taps = juce::jlimit (1, 6, p.taps);
    const bool bounce = p.pingPong && coloured;

    for (int i = 0; i < n; ++i)
    {
        timeL += glide * (goalL - timeL);
        timeR += glide * (goalR - timeR);
        feedback += quick * (p.feedback - feedback);
        width += quick * (p.width - width);
        const bool stay = p.on && type == p.type;
        level = fadeTo (level, stay, 0.025, fs);
        if (level <= 0.0f && p.on) type = p.type;             // the old character has faded out

        float movL, movR;
        if (type == DelayType::tape)
        {
            if (--driftWait <= 0) { driftWait = (int) (fs * 0.23); driftGoal = random.nextFloat() * 2.0f - 1.0f; }
            drift += (float) (1.0 / (fs * 0.3)) * (driftGoal - drift);
            turn (phase, 0.63 / fs);
            turn (phase2, 5.7 / fs);
            movL = movR = depth * (0.7f * sine (phase) + 0.10f * sine (phase2) + 0.8f * drift);
        }
        else
        {
            turn (phase, 0.47 / fs);
            movL = depth * sine (phase);
            movR = depth * sine (phase + 0.25);
        }

        const float fb = 0.98f * feedback;
        float l, r;
        if (type == DelayType::multitap)
        {
            const float mono = 0.5f * (inL[i] + inR[i]);
            l = r = 0.0f;
            float last = 0.0f;
            for (int t = 1; t <= taps; ++t)
            {
                const float x = line.read (0, timeL * (float) t / (float) taps + movL * (float) t / (float) taps);
                // around the circle: each tap further out, on alternating sides
                const float side = (t & 1 ? -1.0f : 1.0f) * (taps == 1 ? 0.0f : 0.35f + 0.6f * (float) (t - 1) / (float) (taps - 1));
                const auto [gl, gr] = equalPowerPan (side);
                const float fade = std::exp2 (-0.32f * (float) (t - 1));
                l += x * gl * fade;
                r += x * gr * fade;
                last = x;
            }
            const float back = high[0].processSample (0, low[0].processSample (0, last));
            line.write (0, mono + fb * std::tanh (back));
            line.write (1, 0.0f);
            if (warm > 0.0f)
            {
                l += warm * (std::tanh (l * push) * pull - l);
                r += warm * (std::tanh (r * push) * pull - r);
            }
        }
        else
        {
            const float offset = coloured && ! bounce ? width * 0.011f * (float) fs : 0.0f;       // wide: the right side answers a little later
            const float a = line.read (0, timeL + movL), b = line.read (1, (type == DelayType::dual ? timeR : timeL) + offset + movR);
            float x[2] { high[0].processSample (0, low[0].processSample (0, a)), high[0].processSample (1, low[0].processSample (1, b)) };
            if (coloured)
                for (int c = 0; c < 2; ++c)
                    x[c] = wear[(size_t) c].processSample (0, std::tanh (x[c] * push) * pull);
            else if (warm > 0.0f)
                for (auto& v : x) v += warm * (std::tanh (v * push) * pull - v);
            l = x[0];
            r = x[1];
            if (bounce)
            {
                line.write (0, 0.5f * (inL[i] + inR[i]) + fb * std::tanh (r));
                line.write (1, fb * std::tanh (l));
            }
            else
            {
                line.write (0, inL[i] + fb * std::tanh (l));
                line.write (1, inR[i] + fb * std::tanh (r));
            }
            if (coloured)
            {
                const float m = 0.5f * (l + r), s = 0.5f * (l - r) * width * 1.25f;
                l = m + s;
                r = m - s;
            }
        }
        line.advance();
        if (smear || diffused > 0.0f)
        {
            diffused += quick * ((smear ? p.diffusion : 0.0f) - diffused);
            if (! smear && diffused < 1.0e-4f) diffused = 0.0f;
            float dl = l, dr = r;
            for (auto& a : diffusers[0]) dl = a.process (dl, 0.62f);
            for (auto& a : diffusers[1]) dr = a.process (dr, 0.62f);
            l += diffused * (dl - l);
            r += diffused * (dr - r);
        }
        outL[i] = l * level;
        outR[i] = r * level;
    }
}

//==============================================================================
// Reverb
//==============================================================================
void VocalReverb::prepare (double sampleRate, int maxBlock)
{
    fs = sampleRate;
    // the core runs at 44.1 / 48 kHz whatever the host does
    const int factor = fs > 150000.0 ? 4 : fs > 75000.0 ? 2 : 1;
    reverb.prepare (fs, factor, maxBlock);
    low.prepare (2);
    high.prepare (2);
    lastLow = lastHigh = -1.0f;
    reset();
}

void VocalReverb::reset() noexcept
{
    reverb.reset();
    low.reset();
    high.reset();
    level = 0.0f;
}

void VocalReverb::process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params& p) noexcept
{
    if (! p.on && level <= 0.0f)
    {
        std::fill_n (outL, n, 0.0f);
        std::fill_n (outR, n, 0.0f);
        return;
    }
    if (p.on && level <= 0.0f) reverb.reset();
    Reverb::Params r;
    r.type = p.type == ReverbType::hall ? Reverb::Type::hall : p.type == ReverbType::plate ? Reverb::Type::plate : Reverb::Type::ambience;
    r.decaySeconds = p.decay;
    r.predelayMs = p.preDelayMs;
    r.size = p.type == ReverbType::ambience ? p.size : (p.type == ReverbType::hall ? 0.62f : 0.5f) + 0.6f * (p.size - 0.5f);
    r.tone = 0.1f;
    r.width = p.width;
    r.modulation = p.type == ReverbType::plate ? 0.25f : 0.35f;
    reverb.setParams (r);
    reverb.process (inL, inR, outL, outR, n);

    if (! juce::exactlyEqual (p.lowCut, lastLow)) { lastLow = p.lowCut; low.setParameters (BiquadType::highPass, fs, lastLow, 0.7071); }
    if (! juce::exactlyEqual (p.highCut, lastHigh)) { lastHigh = p.highCut; high.setParameters (BiquadType::lowPass, fs, juce::jmin ((double) lastHigh, fs * 0.45), 0.7071); }
    for (int i = 0; i < n; ++i)
    {
        level = fadeTo (level, p.on, 0.04, fs);
        float l = outL[i], x = outR[i];
        if (lastLow > 20.5f)    { l = low.processSample (0, l);  x = low.processSample (1, x); }
        if (lastHigh < 19900.0f) { l = high.processSample (0, l); x = high.processSample (1, x); }
        outL[i] = l * level;
        outR[i] = x * level;
    }
}

//==============================================================================
// Modulation
//==============================================================================
void WetFilter::prepare (double sampleRate)
{
    fs = sampleRate;
    low.prepare (2);
    high.prepare (2);
    lastLow = lastHigh = -1.0f;
}

void WetFilter::reset() noexcept { low.reset(); high.reset(); }

void WetFilter::process (float* l, float* r, int n, float lowCut, float highCut) noexcept
{
    float* const x[2] { l, r };
    if (lowCut > 20.5f)
    {
        if (! juce::exactlyEqual (lowCut, lastLow)) { if (lastLow < 0.0f) low.reset(); lastLow = lowCut; low.setParameters (BiquadType::highPass, fs, lowCut, 0.7071); }
        for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) x[c][i] = low.processSample (c, x[c][i]);
    }
    else lastLow = -1.0f;
    if (highCut < 19900.0f)
    {
        if (! juce::exactlyEqual (highCut, lastHigh)) { if (lastHigh < 0.0f) high.reset(); lastHigh = highCut; high.setParameters (BiquadType::lowPass, fs, juce::jmin ((double) highCut, fs * 0.45), 0.7071); }
        for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) x[c][i] = high.processSample (c, x[c][i]);
    }
    else lastHigh = -1.0f;
}

void Modulation::prepare (double sampleRate)
{
    fs = sampleRate;
    filter.prepare (fs);
    line.prepare ((int) (fs * 0.06));
    reset();
}

void Modulation::reset() noexcept
{
    line.reset();
    filter.reset();
    for (auto& s : stages) s.fill (0.0f);
    back.fill (0.0f);
    level = 0.0f;
}

void Modulation::process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params& p) noexcept
{
    if (! p.on && level <= 0.0f)
    {
        std::fill_n (outL, n, 0.0f);
        std::fill_n (outR, n, 0.0f);
        return;
    }
    if (level <= 0.0f) { reset(); type = p.type; depth = p.depth; width = p.width; manual = p.manual; }
    const float quick = onePoleCoeff (25.0, fs);
    const float ms = (float) (fs * 0.001);
    const double step = juce::jlimit (0.0, 20.0, (double) p.hz) / fs;

    for (int i = 0; i < n; ++i)
    {
        depth += quick * (p.depth - depth);
        width += quick * (p.width - width);
        manual += quick * (p.manual - manual);
        level = fadeTo (level, p.on && type == p.type, 0.02, fs);
        if (level <= 0.0f && p.on && type != p.type) { type = p.type; for (auto& s : stages) s.fill (0.0f); back.fill (0.0f); }
        turn (phase, step);
        const float in[2] { inL[i], inR[i] };
        float out[2] {};

        for (int c = 0; c < 2; ++c)
        {
            const double turned = phase + (c == 0 ? 0.0 : 0.25 * width);       // up to a quarter turn between the sides
            if (type == ModType::chorus)
            {
                line.write (c, in[c]);
                const float scale = std::exp2 (1.6f * (manual - 0.5f));                  // Manual: tight to loose
                const float a = scale * (11.0f + 5.5f * depth * sine (turned)), b = scale * (17.0f + 6.5f * depth * sine (turned * 1.0 + 0.37));
                out[c] = 0.75f * (line.read (c, a * ms) + line.read (c, b * ms));
            }
            else if (type == ModType::flanger)
            {
                const float centre = 0.35f * std::pow (20.0f, manual);                  // 0.35 .. 7 ms
                const float swing = std::exp2 (1.6f * depth * sine (turned));
                const float d = line.read (c, juce::jmax (2.5f, centre * swing * ms));
                line.write (c, in[c] + 0.62f * std::tanh (d));
                out[c] = d;
            }
            else
            {
                const float centre = 220.0f * std::pow (16.0f, manual);                 // 220 Hz .. 3.5 kHz
                const float hz = juce::jlimit (40.0f, (float) (fs * 0.4), centre * std::exp2 (1.7f * depth * sine (turned)));
                const float g = std::tan ((float) kPi * hz / (float) fs);
                const float a = (g - 1.0f) / (g + 1.0f);
                float x = in[c] + 0.45f * std::tanh (back[(size_t) c]);
                for (auto& z : stages[(size_t) c])
                {
                    const float y = a * x + z;
                    z = x - a * y;
                    x = y;
                }
                back[(size_t) c] = x;
                out[c] = x;
            }
        }
        line.advance();
        // mono at width 0
        const float m = 0.5f * (out[0] + out[1]), s = 0.5f * (out[0] - out[1]) * width;
        outL[i] = (m + s) * level;
        outR[i] = (m - s) * level;
    }
    filter.process (outL, outR, n, p.lowCut, p.highCut);
    meterPhase = (float) phase;
}

//==============================================================================
// Doubler
//==============================================================================
void Doubler::prepare (double sampleRate)
{
    fs = sampleRate;
    for (auto& t : takes) t.voice.prepare (fs);
    filter.prepare (fs);
    reset();
}

void Doubler::reset() noexcept
{
    level = 0.0f;
    for (auto& t : takes) { t.voice.reset(); t.pitch = t.pitchGoal = t.time = t.timeGoal = 0.0f; t.wait = 0; }
    filter.reset();
}

void Doubler::process (const SampleRing& lead, const MarkTrack& marks, int latency, float* outL, float* outR, int n, const Params& p) noexcept
{
    std::fill_n (outL, n, 0.0f);
    std::fill_n (outR, n, 0.0f);
    if (! p.on && level <= 0.0f) return;
    if (level <= 0.0f) { reset(); spread = p.spread; }
    const double t0 = (double) (lead.end() - n - latency);
    float sung[2][64] {};
    for (int c = 0; c < 2; ++c)
    {
        auto& t = takes[(size_t) c];
        if ((t.wait -= n) <= 0)
        {
            t.wait = (int) (fs * (0.14 + 0.3 * random.nextFloat()));
            t.pitchGoal = random.nextFloat() * 2.0f - 1.0f;
            t.timeGoal = random.nextFloat() * 2.0f - 1.0f;
        }
        const float k = (float) n / (float) fs;
        t.pitch += juce::jmin (1.0f, k / 0.12f) * (t.pitchGoal - t.pitch);
        t.time += juce::jmin (1.0f, k / 0.35f) * (t.timeGoal - t.time);

        const float side = c == 0 ? -1.0f : 1.0f;
        VoiceSettings s;
        s.formant = std::exp2 (side * 0.6f * p.timbre / 12.0f);
        s.unvoicedGain = 0.7f;                    // two more sets of esses would sound like a machine gun
        s.delay = juce::jmax (4.0, p.timingMs * (c == 0 ? 0.82 : 1.18) + 0.28 * p.timingMs * t.time) * 0.001 * fs;
        const float ratio = std::exp2 (p.detune * (0.25f * side + 0.75f * t.pitch) / 1200.0f);
        t.voice.render (lead, marks, t0, sung[c], n, s, [ratio] (const Mark&, double) { return ratio; });
    }

    const float quick = onePoleCoeff (25.0, fs), step = (float) (1.0 / (fs * 0.02)), goal = p.on ? p.gain : 0.0f;
    for (int i = 0; i < n; ++i)
    {
        level = goal > level ? juce::jmin (goal, level + step) : juce::jmax (goal, level - step);
        spread += quick * (p.spread - spread);
        const float y[2] { sung[0][i], sung[1][i] };
        // spread 0: both in the middle, 100 %: hard left and right
        const float near = 0.5f + 0.5f * spread, far = 0.5f - 0.5f * spread;
        outL[i] = level * (near * y[0] + far * y[1]);
        outR[i] = level * (near * y[1] + far * y[0]);
    }
    filter.process (outL, outR, n, p.lowCut, p.highCut);
}

} // namespace stvox
