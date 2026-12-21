#include "Effects.h"

namespace stvox
{

using namespace st::dsp;

namespace
{
    inline float sine (double phase) noexcept { return (float) quickSine (phase); }
    inline void turn (double& phase, double step) noexcept { phase += step; if (phase >= 1.0) phase -= std::floor (phase); }
    /** Level of an effect's switch: fades so that turning it on or off never clicks. */
    inline float fadeTo (float level, bool on, double seconds, double fs) noexcept
    {
        const float step = (float) (1.0 / (seconds * fs));
        return on ? juce::jmin (1.0f, level + step) : juce::jmax (0.0f, level - step);
    }
    /** x = low cut, then high cut. */
    inline void cut (Biquad& low, Biquad& high, float* l, float* r, int n) noexcept
    {
        low.process (l, r, n);
        high.process (l, r, n);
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

void EchoLine::write (int ch, const float* x, int n) noexcept
{
    auto* line = data[(size_t) ch].data();
    const int first = juce::jmin (n, mask + 1 - pos);
    std::copy (x, x + first, line + pos);
    std::copy (x + first, x + n, line);
}

void EchoLine::read (int ch, const float* delays, float* out, int n) const noexcept
{
    jassert (n <= kBlock);
    const auto* line = data[(size_t) ch].data();
    if (st::dsp::allTheSame (delays, n))
    {
        // a delay at rest: neighbouring samples, the same weights
        const float d = juce::jlimit (2.0f, (float) (mask - 3), delays[0]);
        const int whole = (int) d;
        const float t = d - (float) whole;
        float x[kBlock + 3];
        const int from = (pos - whole - 2) & mask, first = juce::jmin (n + 3, mask + 1 - from);
        std::copy (line + from, line + from + first, x);
        std::copy (line, line + (n + 3 - first), x + first);
        for (int i = 0; i < n; ++i) out[i] = between (x[i + 3], x[i + 2], x[i + 1], x[i], t);
        return;
    }
    Row a, b, c, e, t;
    const float most = (float) (mask - 3);
    for (int i = 0; i < n; ++i)
    {
        const float d = juce::jlimit (2.0f, most, delays[i]);
        const int whole = (int) d, at = pos + i - whole;
        t[i] = d - (float) whole;
        a[i] = line[(at + 1) & mask];
        b[i] = line[at & mask];
        c[i] = line[(at - 1) & mask];
        e[i] = line[(at - 2) & mask];
    }
    for (int i = 0; i < n; ++i) out[i] = between (a[i], b[i], c[i], e[i], t[i]);
}

//==============================================================================
void Ducker::process (const float* keyL, const float* keyR, float* l, float* r, int n, float amount) noexcept
{
    if (! juce::exactlyEqual (coeffFs, fs))   // the same values as working them out every block
    {
        coeffFs = fs;
        attackCoeff = onePoleCoeff (6.0, fs); releaseCoeff = onePoleCoeff (190.0, fs); smoothCoeff = onePoleCoeff (12.0, fs);
    }
    const float attack = attackCoeff, release = releaseCoeff, smooth = smoothCoeff;
    const float* const keys[2] { keyL, keyR };
    Row goals;
    loudest (keys, 2, n, goals);
    for (int i = 0; i < n; ++i)
    {
        const float key = goals[i];
        envelope += (key > envelope ? attack : release) * (key - envelope);
        goals[i] = envelope;
    }
    if (amount > 0.0f)
        for (int i = 0; i < n; ++i)
        {
            const float db = quickGainToDb (goals[i], -100.0f);
            const float up = (db + 46.0f) / 28.0f;                                    // -46 dB: free, -18 dB: fully ducked
            const float x = up < 0.0f ? 0.0f : up > 1.0f ? 1.0f : up;
            goals[i] = quickDbToGain (-24.0f * amount * x * x * (3.0f - 2.0f * x));
        }
    else if (gain >= 1.0f) { meterGain = gain; return; }
    else std::fill_n (goals.v, n, 1.0f);
    for (int i = 0; i < n; ++i)
    {
        gain += smooth * (goals[i] - gain);
        goals[i] = gain;
    }
    juce::FloatVectorOperations::multiply (l, goals, n);
    juce::FloatVectorOperations::multiply (r, goals, n);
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
    // the position too: prepared again at a lower rate, a line gets shorter than where it was
    for (auto& ch : diffusers) for (auto& a : ch) { std::fill (a.line.begin(), a.line.end(), 0.0f); a.pos = 0; }
    level = diffused = 0.0f;
    timeL = timeR = 0.0f;
}

/** Everything that moves by itself, sample by sample. */
struct VocalDelay::Control
{
    Row delayL, delayR;          // samples, with the modulation
    Row timeL, moveL;            // Multitap: the two apart
    Row feedback, width, level;
    int change = kBlock;         // the sample from which the new character plays
    DelayType before, after;
};

void VocalDelay::move (Control& c, int n, const Params& p) noexcept
{
    const float goalL = juce::jlimit (0.001f, kMaxSeconds, p.secondsL) * (float) fs;
    const float goalR = juce::jlimit (0.001f, kMaxSeconds, p.type == DelayType::dual ? p.secondsR : p.secondsL) * (float) fs;
    if (timeL <= 0.0f) { timeL = goalL; timeR = goalR; feedback = p.feedback; width = p.width; }
    if (! juce::exactlyEqual (coeffFs, fs))
    {
        coeffFs = fs;
        glideTape = onePoleCoeff (140.0, fs); glideOther = onePoleCoeff (70.0, fs); quick20 = onePoleCoeff (20.0, fs);
    }
    const float glide = p.type == DelayType::tape ? glideTape : glideOther, quick = quick20;
    const bool coloured = type == DelayType::analog || type == DelayType::tape, bounce = p.pingPong && coloured;
    const float depth = p.mod * (float) fs * (type == DelayType::tape ? 0.0016f : 0.0024f);
    const bool moves = depth > 0.0f;
    c.before = c.after = type;
    for (int i = 0; i < n; ++i)
    {
        timeL += glide * (goalL - timeL);
        timeR += glide * (goalR - timeR);
        feedback += quick * (p.feedback - feedback);
        width += quick * (p.width - width);
        const bool stay = p.on && type == p.type;
        level = fadeTo (level, stay, 0.025, fs);
        if (level <= 0.0f && p.on && type != p.type)            // the old character has faded out
        {
            type = c.after = p.type;
            c.change = i;
        }

        float movL = 0.0f, movR = 0.0f;
        if (type == DelayType::tape)
        {
            if (--driftWait <= 0) { driftWait = (int) (fs * 0.23); driftGoal = random.nextFloat() * 2.0f - 1.0f; }
            drift += (float) (1.0 / (fs * 0.3)) * (driftGoal - drift);
            turn (phase, 0.63 / fs);
            turn (phase2, 5.7 / fs);
            if (moves) movL = movR = depth * (0.7f * sine (phase) + 0.10f * sine (phase2) + 0.8f * drift);
        }
        else
        {
            turn (phase, 0.47 / fs);
            if (moves)
            {
                movL = depth * sine (phase);
                movR = depth * sine (phase + 0.25);
            }
        }
        const float offset = coloured && ! bounce ? width * 0.011f * (float) fs : 0.0f;       // wide: the right side answers a little later
        c.timeL[i] = timeL;
        c.moveL[i] = movL;
        c.delayL[i] = timeL + movL;
        c.delayR[i] = (type == DelayType::dual ? timeR : timeL) + offset + movR;
        c.feedback[i] = 0.98f * feedback;
        c.width[i] = width;
        c.level[i] = level;
    }
}

/** n samples from `start` on: no more than the shortest delay, all with the same character. */
void VocalDelay::echo (const float* inL, const float* inR, float* l, float* r, int n, const Control& c, int start, const Params& p) noexcept
{
    const auto now = start < c.change ? c.before : c.after;
    const bool coloured = c.before == DelayType::analog || c.before == DelayType::tape;
    const bool bounce = p.pingPong && coloured;
    const float warm = juce::jmin (1.0f, p.drive * 4.0f);              // the clean types fade their drive in
    const float* fb = c.feedback + start;
    const float gain = push, back = pull;
    Row xl, xr;

    if (now == DelayType::multitap)
    {
        const int taps = juce::jlimit (1, 6, p.taps);
        const float* time = c.timeL + start;
        const float* mov = c.moveL + start;
        Row delays;
        std::fill_n (l, n, 0.0f);
        std::fill_n (r, n, 0.0f);
        for (int t = 1; t <= taps; ++t)
        {
            for (int i = 0; i < n; ++i) delays[i] = time[i] * (float) t / (float) taps + mov[i] * (float) t / (float) taps;
            line.read (0, delays, xl, n);
            // around the circle: each tap further out, on alternating sides
            const float side = (t & 1 ? -1.0f : 1.0f) * (taps == 1 ? 0.0f : 0.35f + 0.6f * (float) (t - 1) / (float) (taps - 1));
            const auto [gl, gr] = equalPowerPan (side);
            const float gainL = gl, gainR = gr, fade = std::exp2 (-0.32f * (float) (t - 1));
            for (int i = 0; i < n; ++i)
            {
                l[i] += xl[i] * gainL * fade;
                r[i] += xl[i] * gainR * fade;
            }
        }
        low[0].process (xl, n, 0);
        high[0].process (xl, n, 0);
        for (int i = 0; i < n; ++i) xl[i] = 0.5f * (inL[i] + inR[i]) + fb[i] * quickTanh (xl[i]);
        std::fill_n (xr.v, n, 0.0f);
        line.write (0, xl, n);
        line.write (1, xr, n);
        if (warm > 0.0f)
            for (auto* y : { l, r })
                for (int i = 0; i < n; ++i) y[i] += warm * (quickTanh (y[i] * gain) * back - y[i]);
        line.advance (n);
        return;
    }

    line.read (0, c.delayL + start, l, n);
    line.read (1, c.delayR + start, r, n);
    cut (low[0], high[0], l, r, n);
    if (coloured)
    {
        for (auto* y : { l, r })
            for (int i = 0; i < n; ++i) y[i] = quickTanh (y[i] * gain) * back;
        wear[0].process (l, n, 0);
        wear[1].process (r, n, 0);
    }
    else if (warm > 0.0f)
        for (auto* y : { l, r })
            for (int i = 0; i < n; ++i) y[i] += warm * (quickTanh (y[i] * gain) * back - y[i]);

    if (bounce)
        for (int i = 0; i < n; ++i)
        {
            xl[i] = 0.5f * (inL[i] + inR[i]) + fb[i] * quickTanh (r[i]);
            xr[i] = fb[i] * quickTanh (l[i]);
        }
    else
        for (int i = 0; i < n; ++i)
        {
            xl[i] = inL[i] + fb[i] * quickTanh (l[i]);
            xr[i] = inR[i] + fb[i] * quickTanh (r[i]);
        }
    line.write (0, xl, n);
    line.write (1, xr, n);
    line.advance (n);
    if (coloured)
    {
        const float* wide = c.width + start;
        for (int i = 0; i < n; ++i)
        {
            const float m = 0.5f * (l[i] + r[i]), s = 0.5f * (l[i] - r[i]) * wide[i] * 1.25f;
            l[i] = m + s;
            r[i] = m - s;
        }
    }
}

void VocalDelay::AllPass::process (float* x, int n, float g) noexcept
{
    const int size = (int) line.size();
    if (pos >= size) pos = 0;
    for (int done = 0; done < n;)
    {
        const int m = juce::jmin (n - done, size - pos);
        float* y = x + done;
        float* past = line.data() + pos;
        Row d;
        std::copy_n (past, m, d.v);
        for (int i = 0; i < m; ++i)
        {
            const float w = y[i] - g * d[i];
            past[i] = w;
            y[i] = d[i] + g * w;
        }
        pos = pos + m == size ? 0 : pos + m;
        done += m;
    }
}

void VocalDelay::smear (float* l, float* r, int n, const Params& p) noexcept
{
    const bool on = p.diffusion > 0.0005f;
    if (! on && diffused <= 0.0f) return;
    const float quick = juce::exactlyEqual (coeffFs, fs) ? quick20 : onePoleCoeff (20.0, fs);
    Row part, wet[2];
    int m = 0;                                  // until it has faded out
    while (m < n && (on || diffused > 0.0f))
    {
        diffused += quick * ((on ? p.diffusion : 0.0f) - diffused);
        if (! on && diffused < 1.0e-4f) diffused = 0.0f;
        part[m++] = diffused;
    }
    for (int c = 0; c < 2; ++c)
    {
        float* y = c == 0 ? l : r;
        std::copy_n (y, m, wet[c].v);
        for (auto& a : diffusers[(size_t) c]) a.process (wet[c], m, 0.62f);
        for (int i = 0; i < m; ++i) y[i] += part[i] * (wet[c][i] - y[i]);
    }
}

void VocalDelay::process (const float* inL, const float* inR, float* outL, float* outR, int n, const Params& p) noexcept
{
    jassert (n <= kBlock);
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
    if (! juce::exactlyEqual (p.drive, lastDrive))
    {
        lastDrive = p.drive;
        push = dbToGain (18.0f * p.drive);
        pull = 1.0f / std::pow (push, 0.8f);
    }

    Control c;
    move (c, n, p);
    float shortest = juce::jmin (juce::FloatVectorOperations::findMinimum (c.delayL.v, n), juce::FloatVectorOperations::findMinimum (c.delayR.v, n));
    if (c.before == DelayType::multitap || c.after == DelayType::multitap) shortest /= (float) juce::jlimit (1, 6, p.taps);
    const int most = EchoLine::blockFor (shortest * 0.9999f);
    for (int start = 0; start < n;)
    {
        const int m = juce::jmin (most, (start < c.change ? juce::jmin (n, c.change) : n) - start);
        echo (inL + start, inR + start, outL + start, outR + start, m, c, start, p);
        start += m;
    }
    smear (outL, outR, n, p);
    juce::FloatVectorOperations::multiply (outL, c.level, n);
    juce::FloatVectorOperations::multiply (outR, c.level, n);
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
    if (lastLow > 20.5f)     low.process (outL, outR, n);
    if (lastHigh < 19900.0f) high.process (outL, outR, n);
    if (p.on && level >= 1.0f) return;
    Row levels;
    for (int i = 0; i < n; ++i) levels[i] = level = fadeTo (level, p.on, 0.04, fs);
    juce::FloatVectorOperations::multiply (outL, levels, n);
    juce::FloatVectorOperations::multiply (outR, levels, n);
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
    if (lowCut > 20.5f)
    {
        if (! juce::exactlyEqual (lowCut, lastLow)) { if (lastLow < 0.0f) low.reset(); lastLow = lowCut; low.setParameters (BiquadType::highPass, fs, lowCut, 0.7071); }
        low.process (l, r, n);
    }
    else lastLow = -1.0f;
    if (highCut < 19900.0f)
    {
        if (! juce::exactlyEqual (highCut, lastHigh)) { if (lastHigh < 0.0f) high.reset(); lastHigh = highCut; high.setParameters (BiquadType::lowPass, fs, juce::jmin ((double) highCut, fs * 0.45), 0.7071); }
        high.process (l, r, n);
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
    if (! juce::exactlyEqual (coeffFs, fs)) { coeffFs = fs; quick25 = onePoleCoeff (25.0, fs); }
    const float quick = quick25;
    const float ms = (float) (fs * 0.001);
    const double step = juce::jlimit (0.0, 20.0, (double) p.hz) / fs;

    Row depths, widths, manuals, levels, swing[2], other[2], shift;
    int change = n;                                             // the sample from which the new type plays
    const auto before = type;
    for (int i = 0; i < n; ++i)
    {
        depth += quick * (p.depth - depth);
        width += quick * (p.width - width);
        manual += quick * (p.manual - manual);
        level = fadeTo (level, p.on && type == p.type, 0.02, fs);
        if (level <= 0.0f && p.on && type != p.type) { type = p.type; change = i; }
        turn (phase, step);
        depths[i] = depth;
        widths[i] = width;
        manuals[i] = manual;
        levels[i] = level;
        swing[0][i] = sine (phase);
        swing[1][i] = sine (phase + 0.25 * width);              // up to a quarter turn between the sides
        if (type == ModType::chorus)
        {
            other[0][i] = sine (phase + 0.37);
            other[1][i] = sine (phase + 0.25 * width + 0.37);
        }
    }
    // what Manual stands for: a factor on a power of it, the same for all samples while it rests
    auto curve = [&] (int from, int to, auto&& f)
    {
        if (st::dsp::allTheSame (manuals + from, to - from)) std::fill (shift + from, shift + to, f (manuals[from]));
        else for (int i = from; i < to; ++i) shift[i] = f (manuals[i]);
    };

    float* const outs[2] { outL, outR };
    const float* const ins[2] { inL, inR };
    for (int from = 0; from < n;)
    {
        const int to = from < change ? change : n;
        const auto now = from < change ? before : type;
        if (from == change) { for (auto& s : stages) s.fill (0.0f); back.fill (0.0f); }
        if (now == ModType::chorus)
        {
            curve (from, to, [] (float x) { return std::exp2 (1.6f * (x - 0.5f)); });                  // Manual: tight to loose
            for (int c = 0; c < 2; ++c) line.write (c, ins[c] + from, to - from);
            for (int c = 0; c < 2; ++c)
            {
                Row first, second;
                for (int i = from; i < to; ++i)
                {
                    const float a = shift[i] * (11.0f + 5.5f * depths[i] * swing[c][i]), b = shift[i] * (17.0f + 6.5f * depths[i] * other[c][i]);
                    first[i - from] = a * ms;
                    second[i - from] = b * ms;
                }
                line.read (c, first, first, to - from);
                line.read (c, second, second, to - from);
                for (int i = from; i < to; ++i) outs[c][i] = 0.75f * (first[i - from] + second[i - from]);
            }
            line.advance (to - from);
        }
        else if (now == ModType::flanger)
        {
            curve (from, to, [] (float x) { return 0.35f * std::pow (20.0f, x); });                    // 0.35 .. 7 ms
            Row delays[2];
            float shortest = 1.0e6f;
            for (int c = 0; c < 2; ++c)
            {
                for (int i = from; i < to; ++i)
                {
                    const float d = shift[i] * (float) quickExp2 (1.6f * depths[i] * swing[c][i]) * ms;
                    delays[c][i] = d > 2.5f ? d : 2.5f;
                }
                shortest = juce::jmin (shortest, juce::FloatVectorOperations::findMinimum (delays[c] + from, to - from));
            }
            const int most = EchoLine::blockFor (shortest);
            for (int start = from; start < to;)
            {
                const int m = juce::jmin (most, to - start);
                for (int c = 0; c < 2; ++c)
                {
                    float* d = outs[c] + start;
                    Row x;
                    line.read (c, delays[c] + start, d, m);
                    for (int i = 0; i < m; ++i) x[i] = ins[c][start + i] + 0.62f * quickTanh (d[i]);
                    line.write (c, x, m);
                }
                line.advance (m);
                start += m;
            }
        }
        else
        {
            curve (from, to, [] (float x) { return 220.0f * std::pow (16.0f, x); });                   // 220 Hz .. 3.5 kHz
            const float most = (float) (fs * 0.4);
            for (int c = 0; c < 2; ++c)
            {
                Row turns;
                for (int i = from; i < to; ++i)
                {
                    const float hz = shift[i] * (float) quickExp2 (1.7f * depths[i] * swing[c][i]);
                    turns[i] = (hz < 40.0f ? 40.0f : hz > most ? most : hz) / (float) fs;
                }
                for (int i = from; i < to; ++i)
                {
                    // (tan (pi t) - 1) / (tan (pi t) + 1) without the tangent's pole
                    const double sn = quickSine (0.5 * turns[i]), cs = quickSine (0.5 * turns[i] + 0.25);
                    turns[i] = (float) ((sn - cs) / (sn + cs));
                }
                auto z = stages[(size_t) c];
                float last = back[(size_t) c];
                for (int i = from; i < to; ++i)
                {
                    const float a = turns[i];
                    float x = ins[c][i] + 0.45f * quickTanh (last);
                    for (auto& s : z)
                    {
                        const float y = a * x + s;
                        s = x - a * y;
                        x = y;
                    }
                    last = x;
                    outs[c][i] = x;
                }
                stages[(size_t) c] = z;
                back[(size_t) c] = last;
            }
            line.advance (to - from);
        }
        from = to;
    }
    for (int i = 0; i < n; ++i)
    {
        // mono at width 0
        const float m = 0.5f * (outL[i] + outR[i]), s = 0.5f * (outL[i] - outR[i]) * widths[i];
        outL[i] = (m + s) * levels[i];
        outR[i] = (m - s) * levels[i];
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

    if (! juce::exactlyEqual (coeffFs, fs)) { coeffFs = fs; quick25 = onePoleCoeff (25.0, fs); }
    const float quick = quick25, step = (float) (1.0 / (fs * 0.02)), goal = p.on ? p.gain : 0.0f;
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
