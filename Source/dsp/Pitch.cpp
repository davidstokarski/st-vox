#include "Pitch.h"

namespace stvox
{

//==============================================================================
// SampleRing
//==============================================================================
namespace
{
    constexpr int kPhases = 1024;

    /** 8-point windowed-sinc interpolation kernels: row p reads at the fraction p / kPhases. */
    struct KernelTable
    {
        std::vector<float> k;
        KernelTable() : k ((size_t) ((kPhases + 1) * 8))
        {
            for (int p = 0; p <= kPhases; ++p)
            {
                const double f = (double) p / kPhases;
                double sum = 0.0, row[8];
                for (int i = 0; i < 8; ++i)
                {
                    const double x = (double) (i - 3) - f;                 // taps at -3..+4
                    const double s = std::abs (x) < 1.0e-9 ? 1.0 : std::sin (st::dsp::kPi * x) / (st::dsp::kPi * x);
                    const double r = x / 4.0;
                    const double w = std::abs (r) >= 1.0 ? 0.0 : juce::dsp::SpecialFunctions::besselI0 (5.5 * std::sqrt (1.0 - r * r)) / juce::dsp::SpecialFunctions::besselI0 (5.5);
                    row[i] = s * w;
                    sum += row[i];
                }
                for (int i = 0; i < 8; ++i) k[(size_t) (p * 8 + i)] = (float) (row[i] / sum);
            }
        }
    };
    const KernelTable& kernelTable() { static const KernelTable t; return t; }
}

const float* SampleRing::kernel (float fraction) noexcept
{
    static const float* table = kernelTable().k.data();
    return table + juce::jlimit (0, kPhases, (int) (fraction * (float) kPhases + 0.5f)) * 8;
}

void SampleRing::prepare (int minimumSize)
{
    kernelTable();
    const int size = juce::nextPowerOfTwo (minimumSize);
    data.assign ((size_t) (size + kGuard), 0.0f);
    mask = size - 1;
    pos = 0;
}

void SampleRing::reset() noexcept
{
    std::fill (data.begin(), data.end(), 0.0f);
    pos = 0;
}

void SampleRing::write (const float* x, int n) noexcept
{
    const auto size = (size_t) (mask + 1);
    int done = 0;
    while (done < n)
    {
        const auto w = (size_t) (pos & mask);
        const int chunk = juce::jmin (n - done, (int) (size - w));
        std::copy_n (x + done, chunk, data.data() + w);
        if (w < (size_t) kGuard)
        {
            const int g = juce::jmin (chunk, (int) ((size_t) kGuard - w));
            std::copy_n (x + done, g, data.data() + size + w);
        }
        pos += chunk;
        done += chunk;
    }
}

//==============================================================================
// MarkTrack
//==============================================================================
void MarkTrack::add (Mark m) noexcept
{
    if (count > 0)
    {
        auto& p = marks[(size_t) ((count - 1) & (kSize - 1))];
        const float gap = (float) (m.time - p.time);
        // neighbours within one voiced stretch share the exact distance; elsewhere a voice is as wide as its period
        const bool joined = m.voiced && p.voiced && gap > 0.5f * p.period && gap < 1.6f * p.period;
        m.left = joined ? gap : m.period;
        p.right = joined ? gap : p.period;
    }
    else m.left = m.period;
    m.right = m.period;
    marks[(size_t) (count & (kSize - 1))] = m;
    ++count;
}

int64_t MarkTrack::nearest (double t) const noexcept
{
    if (count == 0) return -1;
    const int64_t first = oldest();
    for (int64_t i = count - 1; i >= first; --i)
    {
        if ((*this)[i].time <= t)
        {
            if (i + 1 < count && (*this)[i + 1].time - t < t - (*this)[i].time) return i + 1;
            return i;
        }
    }
    return first;
}

int64_t MarkTrack::firstVoiced (double from, double to) const noexcept
{
    int64_t found = -1;
    const int64_t first = oldest();
    for (int64_t i = count - 1; i >= first && (*this)[i].time > from; --i)
        if ((*this)[i].voiced && (*this)[i].time <= to) found = i;
    return found;
}

//==============================================================================
// PitchTracker
//==============================================================================
void PitchTracker::prepare (double sampleRate)
{
    fs = sampleRate;
    decimation = juce::jmax (1, juce::roundToInt (fs / 12000.0));
    hop = juce::jmax (16, juce::roundToInt (fs * 0.00267));
    grid = fs * 0.005;
    low.prepare ((int) (fs * 0.25));
    dark.prepare ((int) (fs * 0.1));
    for (auto* f : { &lowPass1, &lowPass2, &highPass }) f->prepare (1);
    lowPass1.setParameters (st::dsp::BiquadType::lowPass, fs, 1900.0, 0.5412);
    lowPass2.setParameters (st::dsp::BiquadType::lowPass, fs, 1900.0, 1.3066);
    highPass.setParameters (st::dsp::BiquadType::highPass, fs, 50.0, 0.7071);
    // a vowel can ring its second harmonic far above the fundamental: the slope brings the fundamental forward again
    tilt.prepare (fs, 1);
    tilt.setType (st::dsp::OnePoleType::lowPass);
    tilt.setCutoff (500.0);
    const int most = (int) (fs / decimation * 0.06) + 64;
    work.assign ((size_t) most, 0.0f);
    prefix.assign ((size_t) most + 1, 0.0);
    nsdf.assign ((size_t) most + 8, 0.0f);
    setLatency (latency, lowLatency);
    reset();
}

void PitchTracker::setLatency (int samples, bool l) noexcept
{
    latency = samples;
    lowLatency = l;
    const double rate = fs / decimation;
    minLag = juce::jmax (4, (int) std::floor (rate / 1100.0));
    maxLag = (int) std::ceil (rate / (l ? 75.0 : 62.0));
    window = (int) (rate * (l ? 0.0125 : 0.020));
}

void PitchTracker::reset() noexcept
{
    low.reset();
    dark.reset();
    for (auto* f : { &lowPass1, &lowPass2, &highPass }) f->reset();
    tilt.reset();
    frames.fill ({});
    path.fill ({});
    path[0].chosen = 0;
    frameCount = 1;            // an unvoiced frame at time 0
    loudest = -100.0f;
    habit = anchor = 0.0f;
    sinceHop = 0;
}

PitchTracker::Frame PitchTracker::at (double time) const noexcept
{
    const int64_t first = std::max<int64_t> (0, frameCount - kFrames);
    for (int64_t i = frameCount - 1; i >= first; --i)
    {
        const auto& a = frames[(size_t) (i & (kFrames - 1))];
        if (a.time <= time || i == first)
        {
            if (i == frameCount - 1) return a;
            const auto& b = frames[(size_t) ((i + 1) & (kFrames - 1))];
            const double x = juce::jlimit (0.0, 1.0, (time - a.time) / juce::jmax (1.0, b.time - a.time));
            if (a.period > 0.0f && b.period > 0.0f && std::abs (a.period - b.period) < 0.12f * a.period)
                return { time, a.period + (float) x * (b.period - a.period), a.clarity };
            return x < 0.5 ? a : b;
        }
    }
    return latest();
}

void PitchTracker::process (const float* x, int n, MarkTrack& track) noexcept
{
    float filtered[64], darker[64];
    while (n > 0)
    {
        const int m = juce::jmin (n, 64, hop - sinceHop);
        // Sample by sample, in double between the filters, and the correlation below summed in order: the marks are chosen by
        // the best score, so rounding anywhere in the tracker can move a mark, and the tuned voice with it. It costs little.
        for (int i = 0; i < m; ++i)
        {
            const auto s = lowPass2.processSample (0, lowPass1.processSample (0, highPass.processSample (0, x[i])));
            filtered[i] = (float) s;
            darker[i] = (float) tilt.processSample (0, s);
        }
        low.write (filtered, m);
        dark.write (darker, m);
        sinceHop += m;
        x += m;
        n -= m;
        if (sinceHop == hop)
        {
            sinceHop = 0;
            analyse();
            placeMarks (track);
        }
    }
}

namespace
{
    // The costs of the path. A frame costs 1 - clarity; these say what else has to be paid.
    constexpr float kNoVoice = 0.42f;            // a frame without voice: a clarity of 0.58 is as good
    constexpr float kOnOff = 0.2f;               // the voice starts or stops
    constexpr float kLonger = 0.11f;             // per octave below the clearest candidate: two periods look as alike as one
    constexpr float kRegister = 0.15f;           // per octave away from where the voice has been singing
    float leap (float a, float b) noexcept       // from one period to another
    {
        const float octaves = std::abs (std::log2 (a / b));
        return octaves < 0.03f ? 0.5f * octaves : juce::jmin (0.6f, 0.015f + 1.2f * (octaves - 0.03f));
    }
}

void PitchTracker::analyse() noexcept
{
    // the newest `window` samples (decimated) against those a lag earlier, for every lag. The period of a lag belongs to the
    // middle of both windows: the shorter it is, the more recent.
    const int total = window + maxLag + 2;
    const int64_t start = low.end() - (int64_t) (total - 1) * decimation - 1;
    const auto centre = [&] (double lag) { return (double) low.end() - 1.0 - 0.5 * ((double) window + lag) * decimation; };

    const auto& before = path[(size_t) ((frameCount - 1) & (kPath - 1))];
    auto& column = path[(size_t) (frameCount & (kPath - 1))];
    column.count = 1;
    column.chosen = -1;
    auto& silence = column.options[0];
    silence = {};
    const float lastPeriod = latest().period;
    silence.time = centre (lastPeriod > 0.0f ? lastPeriod / (float) decimation : 0.25 * maxLag);
    float noVoice = 0.0f;

    double energy = 0.0;
    if (start >= 0)
    {
        prefix[0] = 0.0;
        dark.copy (start, decimation, work.data(), total);
        for (int i = 0; i < total; ++i)
        {
            const float s = work[(size_t) i];
            energy += (double) s * s;
            prefix[(size_t) i + 1] = energy;
        }
        energy /= total;
    }
    const float level = (float) (10.0 * std::log10 (energy + 1.0e-14));
    loudest = juce::jmax (level, loudest - 4.0f * (float) (hop / fs));
    if (energy > 1.0e-10)                                      // -100 dB: silence
    {
        // The further below the voice so far, the clearer it has to be: soft singing is as regular as loud singing, breath and
        // room are not (25 dB down a clarity of nearly 0.8 is needed). Far below it is hum, a neighbour, the tail of the room.
        const float below = loudest - level;
        noVoice = kNoVoice - 0.015f * juce::jlimit (0.0f, 26.0f, below - 12.0f) - 0.03f * juce::jlimit (0.0f, 20.0f, below - 42.0f);

        correlateAll();
        auto isPeak = [&] (int lag) { return nsdf[(size_t) lag] > 0.3f && nsdf[(size_t) lag] >= nsdf[(size_t) lag - 1] && nsdf[(size_t) lag] > nsdf[(size_t) lag + 1]; };
        float clearest = 0.0f, clearestLag = 1.0f;
        for (int lag = juce::jmax (3, minLag - 1); lag < maxLag; ++lag)
        {
            if (! isPeak (lag)) continue;
            const float a = nsdf[(size_t) lag - 1], b = nsdf[(size_t) lag], c = nsdf[(size_t) lag + 1];
            const float d = a - 2.0f * b + c;
            const float offset = std::abs (d) > 1.0e-9f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / d) : 0.0f;
            Candidate o;
            o.period = ((float) lag + offset) * (float) decimation;
            o.clarity = juce::jmin (1.0f, b - 0.25f * (a - c) * offset);
            o.time = centre ((float) lag + offset);
            if (o.clarity > clearest) { clearest = o.clarity; clearestLag = o.period; }
            o.total = kLonger * std::log2 (o.period) - o.clarity;
            // the best few stay: a high voice repeats itself at a dozen multiples of its period
            int slot = column.count;
            if (slot < kCandidates) ++column.count;
            else
            {
                slot = 1;
                for (int i = 2; i < kCandidates; ++i) if (column.options[(size_t) i].total > column.options[(size_t) slot].total) slot = i;
                if (column.options[(size_t) slot].total <= o.total) continue;
            }
            column.options[(size_t) slot] = o;
        }
        for (int i = 1; i < column.count; ++i)
        {
            auto& o = column.options[(size_t) i];
            o.total += 1.0f - kLonger * std::log2 (clearestLag);
            if (habit > 0.0f) o.total += kRegister * juce::jmax (0.0f, std::abs (std::log2 (o.period / habit)) - 0.5f);
        }
        silence.clarity = clearest;
    }
    silence.total = noVoice;

    // the cheapest way to every candidate
    float cheapest = 1.0e9f;
    int best = 0;
    for (int i = 0; i < column.count; ++i)
    {
        auto& o = column.options[(size_t) i];
        float least = 1.0e9f;
        for (int j = 0; j < before.count; ++j)
        {
            const auto& p = before.options[(size_t) j];
            const float step = p.total + (i == 0 && j == 0 ? 0.0f : i == 0 || j == 0 ? kOnOff : leap (p.period, o.period));
            if (step < least) { least = step; o.from = j; }
        }
        o.total += least;
        if (o.total < cheapest) { cheapest = o.total; best = i; }
    }
    for (int i = 0; i < column.count; ++i) column.options[(size_t) i].total -= cheapest;      // only differences count
    ++frameCount;

    // follow it back as far as it differs from what was believed before
    for (int64_t f = frameCount - 1; f > std::max<int64_t> (0, frameCount - kPath); --f)
    {
        auto& c = path[(size_t) (f & (kPath - 1))];
        if (c.chosen == best) break;
        c.chosen = best;
        auto& o = c.options[(size_t) best];
        if (o.period > 0.0f && ! o.refined) refine (o);
        frames[(size_t) (f & (kFrames - 1))] = { o.time, o.period, o.clarity };
        best = o.from;
    }
    if (const auto& now = latest(); now.period > 0.0f && now.clarity > 0.8f)
        habit = habit > 0.0f ? habit * std::pow (now.period / habit, (float) juce::jmin (1.0, hop / fs / 1.2)) : now.period;
}

/** The exact period, from the signal at its full rate. */
void PitchTracker::refine (Candidate& o) const noexcept
{
    o.refined = true;
    if (decimation < 2) return;
    const int guess = juce::roundToInt (o.period);
    // half the comparison window: over less than 14 ms a rough voice trembles by a quarter of a semitone
    const int half = juce::jmin (window * decimation / 2, juce::jlimit ((int) (fs * 0.007), (int) (fs * 0.0125), guess));
    const int range = juce::jmax (2, decimation / 2 + 1);
    const int step = juce::jmax (1, decimation / 2);
    float values[40] {};
    int top = 0;
    const int count = juce::jmin (39, 2 * range + 1);
    for (int i = 0; i < count; ++i)
    {
        const int lag = guess - range + i;
        const auto a = (int64_t) o.time - lag / 2;
        values[i] = correlate (a, a + lag, half, step);
        if (values[i] > values[top]) top = i;
    }
    if (top == 0 || top == count - 1) return;
    const float d = values[top - 1] - 2.0f * values[top] + values[top + 1];
    const float offset = std::abs (d) > 1.0e-12f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (values[top - 1] - values[top + 1]) / d) : 0.0f;
    o.period = (float) (guess - range + top) + offset;
}

/** nsdf[lag] for every lag up to maxLag: twice the product of the newest window with the one a lag earlier, over their
    energies. Four neighbouring lags read four neighbouring samples. */
void PitchTracker::correlateAll() noexcept
{
    using namespace st::dsp;
    const int newest = maxLag + 2;                               // where the newest window starts in `work`
    const double own = prefix[(size_t) (newest + window)] - prefix[(size_t) newest];
    const float* b = work.data() + newest;
    for (int lag = juce::jmax (2, minLag - 2); lag <= maxLag; lag += 16)
    {
        Float4 sum[4] { four (0.0f), four (0.0f), four (0.0f), four (0.0f) };
        // lags lag .. lag + 15, the longest first; past maxLag + 2 there is nothing to read
        const int first = juce::jmin (lag, maxLag - 13);
        const float* a = b - first - 15;
        for (int j = 0; j < window; ++j)
        {
            const Float4 x = four (b[j]);
            for (int q = 0; q < 4; ++q) sum[q] += x * load4 (a + j + 4 * q);
        }
        for (int k = 0; k < 16; ++k)
        {
            const int l = first + 15 - k, from = newest - l;
            if (l > maxLag + 1) continue;
            const double norm = own + prefix[(size_t) (from + window)] - prefix[(size_t) from];
            nsdf[(size_t) l] = norm > 1.0e-16 ? (float) (2.0 * lane (sum[k / 4], k % 4) / norm) : 0.0f;
        }
    }
}

void SampleRing::copy (int64_t first, int step, float* to, int count) const noexcept
{
    for (int i = 0; i < count; ++i) to[i] = data[(size_t) ((first + (int64_t) i * step) & mask)];
}

/** Normalised correlation of the low-passed signal around two positions. */
float PitchTracker::correlate (int64_t a, int64_t b, int half, int step) const noexcept
{
    float sum = 0.0f, ea = 1.0e-12f, eb = 1.0e-12f;
    for (int j = -half; j <= half; j += step)
    {
        const float x = low.at (a + j), y = low.at (b + j);
        sum += x * y;
        ea += x * x;
        eb += y * y;
    }
    return sum / std::sqrt (ea * eb);
}

void PitchTracker::placeMarks (MarkTrack& track) noexcept
{
    const int64_t end = low.end();
    const double known = latest().time;            // the newest frame stands in beyond it

    for (int guard = 0; guard < 64; ++guard)
    {
        const double from = track.empty() ? 0.0 : track.last().time;
        const bool wasVoiced = ! track.empty() && track.last().voiced;

        // what is the voice doing one step ahead?
        const double step1 = wasVoiced ? (double) track.last().period : grid;
        const double ahead = from + step1;
        if (ahead > (double) end) return;
        if (! lowLatency)
        {
            // a grain starts one period before its mark and looks half a period further for a nearer one
            const double needed = (double) (end - latency) + 1.6 * juce::jmax (step1, grid * 0.8) + hop + 64;
            if (ahead > needed || ahead > known) return;
        }
        const Frame f = at (ahead);

        Mark m;
        if (f.period <= 0.0f)
        {
            m.time = from + grid;
            if (m.time > (double) end) return;
            m.period = (float) grid;
            track.add (m);
            continue;
        }

        const int period = juce::roundToInt (f.period);
        if (! wasVoiced)
        {
            // a voiced stretch begins: start on the point that is the strongest over the periods recorded so far. The first one
            // alone is often still too weak to tell, and the whole note keeps the phase it starts with.
            const auto first = (int64_t) from + (int64_t) (grid * 0.3);
            if (first + period + 2 > end) return;
            std::array<int64_t, 8> starts { first };
            int periods = 1;
            for (double next = (double) first + f.period; periods < (int) starts.size(); ++periods)
            {
                const Frame g = at (next);
                if (g.period <= 0.0f || next + period + 2 > (double) end) break;
                starts[(size_t) periods] = (int64_t) next;
                next += g.period;
            }
            int64_t peak = first;
            float most = -1.0f;
            for (int i = 0; i < period; ++i)
            {
                float v = 0.0f;
                for (int k = 0; k < periods; ++k) v += std::abs (low.at (starts[(size_t) k] + i));
                if (v > most) { most = v; peak = first + i; }
            }
            anchor = most / (float) periods;
            m.time = (double) peak;
        }
        else
        {
            // one period on, at the offset where the waveform matches the last mark best
            const auto last = (int64_t) std::llround (track.last().time);
            const double expected = from + f.period;
            const auto centre = (int64_t) std::llround (expected);
            const int half = juce::jmax (12, period / 2);
            const int range = juce::jmax (3, period / 7);
            if (centre + range + half + 2 > end) return;

            const int step = juce::jmax (1, juce::jmin (decimation / 2, period / 24));
            float strongest = 1.0e-9f;
            for (int64_t i = centre - half; i <= centre + half; i += step) strongest = juce::jmax (strongest, std::abs (low.at (i)));
            if (strongest > 4.0f * anchor)
            {
                // the voice has risen a lot since its phase was chosen, maybe from the breath before it: choose again if that was wrong
                anchor = strongest;
                int64_t peak = centre;
                float most = 0.0f;
                for (int64_t i = centre - period / 2; i < centre + period - period / 2; ++i)
                    if (const float v = std::abs (low.at (i)); v > most) { most = v; peak = i; }
                if (std::abs ((double) (peak - centre)) > range && std::abs (low.at (centre)) < 0.6f * most)
                {
                    m.time = (double) peak;
                    m.voiced = true;
                    m.period = f.period;
                    m.note = noteOf (f.period);
                    track.add (m);
                    continue;
                }
            }
            auto score = [&] (int offset)
            {
                const float s = correlate (last, centre + offset, half, step);
                return s + 0.06f * std::abs (low.at (centre + offset)) / strongest - 0.10f * std::abs ((float) offset) / (float) range;
            };
            int best = 0;
            float top = -10.0f;
            for (int o = -range; o <= range; o += step)
                if (const float s = score (o); s > top) { top = s; best = o; }
            if (step > 1)
                for (int o = juce::jmax (-range, best - step + 1); o <= juce::jmin (range, best + step - 1); ++o)
                    if (const float s = score (o); s > top) { top = s; best = o; }
            const float a = score (best - 1), b = score (best), c = score (best + 1);
            const float d = a - 2.0f * b + c;
            const float fraction = std::abs (d) > 1.0e-9f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / d) : 0.0f;
            // fractional positions are relative to the last mark's own fraction
            m.time = (double) (centre + best) + fraction + (track.last().time - (double) last);
        }
        m.voiced = true;
        m.period = f.period;
        m.note = noteOf (f.period);
        track.add (m);
    }
}

//==============================================================================
// PsolaVoice
//==============================================================================
void PsolaVoice::reset() noexcept
{
    running = false;
    numGrains = 0;
    next = previous = 0.0;
    previousVoiced = follow = false;
    followed = -1;
    balance = 1.0f;
}

float PsolaVoice::loudness (const SampleRing& ring, const Mark& m, double spacing) const noexcept
{
    using namespace st::dsp;
    // the grain at about 24 kHz
    const int step = juce::jmax (1, juce::roundToInt (fs / 24000.0));
    const int left = juce::jlimit (4, 510, (int) (m.left / (float) step)), right = juce::jlimit (4, 510, (int) (m.right / (float) step));
    const int lag = juce::jmax (2, juce::roundToInt (spacing / step)), size = left + right + 1;
    auto centre = (int64_t) std::llround (m.time);
    for (int i = 0; i < 4 && centre + (int64_t) right * step >= ring.end(); ++i) centre -= juce::jmax (1, (int) m.left);   // not recorded yet: one period earlier
    if (centre + (int64_t) right * step >= ring.end() || centre - (int64_t) left * step < 0) return balance;

    alignas (16) std::array<float, 1024> grain;
    float source = 1.0e-12f, sum = 0.0f;
    // Left half: j = -left .. -1, cos(pi * j / left) starts at -1 and rotates by +pi / left
    {
        const double ang = kPi / (double) left;
        const double dc = std::cos (ang), ds = std::sin (ang);
        double c = -1.0, s = 0.0;
        for (int i = 0; i < left; ++i)
        {
            const float x = ring.at (centre + (int64_t) (i - left) * step);
            const float w = 0.5f + 0.5f * (float) c;
            grain[(size_t) i] = w * x;
            source += w * x * x;
            const double nc = c * dc - s * ds;
            s = s * dc + c * ds;
            c = nc;
        }
    }
    // Centre: j = 0, w = 1.0f
    {
        const float x = ring.at (centre);
        grain[(size_t) left] = x;
        source += x * x;
    }
    // Right half: j = 1 .. right, cos(pi * j / right) starts at cos(pi / right)
    {
        const double ang = kPi / (double) right;
        const double dc = std::cos (ang), ds = std::sin (ang);
        double c = dc, s = ds;
        for (int j = 1; j <= right; ++j)
        {
            const float x = ring.at (centre + (int64_t) j * step);
            const float w = 0.5f + 0.5f * (float) c;
            grain[(size_t) (left + j)] = w * x;
            source += w * x * x;
            const double nc = c * dc - s * ds;
            s = s * dc + c * ds;
            c = nc;
        }
    }
    // power of the grains laid over each other: their autocorrelation at every multiple of the spacing
    for (int shift = 0; shift < size; shift += lag)
    {
        const float* a = grain.data() + shift;
        const float* b = grain.data();
        const int len = size - shift;
        Float4 v0 = four (0.0f), v1 = four (0.0f);
        int i = 0;
        for (; i + 8 <= len; i += 8)
        {
            v0 += load4 (a + i)     * load4 (b + i);
            v1 += load4 (a + i + 4) * load4 (b + i + 4);
        }
        v0 += v1;
        float r = (lane (v0, 0) + lane (v0, 1)) + (lane (v0, 2) + lane (v0, 3));
        for (; i < len; ++i) r += a[i] * b[i];
        sum += shift == 0 ? r : 2.0f * r;
    }
    if (source < 1.0e-8f) return balance;
    const float flat = (float) lag / (0.5f * (float) (left + right));            // what render() has corrected already
    const float power = juce::jmax (1.0e-4f * source, sum) * flat / (float) lag, own = source / (0.5f * (float) (left + right));
    return juce::jlimit (0.4f, 4.0f, std::pow (own / power, 0.42f));             // most of the way: a little of the difference is natural
}

void PsolaVoice::remove (int index) noexcept
{
    for (int i = index + 1; i < numGrains; ++i) grains[(size_t) i - 1] = grains[(size_t) i];
    --numGrains;
}

void PsolaVoice::mix (const SampleRing& ring, double t0, float* out, int n) noexcept
{
    using namespace st::dsp;
    const double lastReadable = (double) ring.end() - 5.0;
    const float* const ringData = ring.rawData();
    const int64_t mask = ring.ringMask();
    for (int g = numGrains; --g >= 0;)
    {
        const Grain& grain = grains[(size_t) g];
        const double end = grain.time + grain.right;
        if (end <= t0) { remove (g); continue; }

        const int first = juce::jmax (0, (int) std::ceil (grain.time - grain.left - t0));
        const int last = juce::jmin (n - 1, (int) std::floor (end - t0));
        const int centre = (int) std::ceil (grain.time - t0);
        const bool steady = juce::exactlyEqual (grain.rate, 1.0f);

        auto run = [&] (int a, int b, float half)
        {
            if (b < a) return;
            double position = grain.source + (t0 + a - grain.time) * grain.rate;
            if (position > lastReadable) return;
            int endIdx = b;
            if (position + (double) (b - a) * grain.rate > lastReadable)
            {
                endIdx = juce::jmin (b, a + (int) std::floor ((lastReadable - position) / grain.rate));
                while (endIdx > a && position + (double) (endIdx - a) * grain.rate > lastReadable) --endIdx;
                while (endIdx < b && position + (double) (endIdx + 1 - a) * grain.rate <= lastReadable) ++endIdx;
            }
            // raised cosine, turned sample by sample
            const double step = kPi / half;
            const double angle = (t0 + a - grain.time) * step;
            float c = (float) std::cos (angle), s = (float) std::sin (angle);
            const float dc = (float) std::cos (step), ds = (float) std::sin (step);
            const float gain = grain.gain;

            if (steady)
            {
                auto whole = (int64_t) std::floor (position);
                const float* k = SampleRing::kernel ((float) (position - (double) whole));
                const Float4 kLo = load4 (k), kHi = load4 (k + 4);
                const size_t base0 = (size_t) ((whole - 3) & mask);
                const int count = endIdx - a + 1;
                if (base0 + (size_t) (count - 1) <= (size_t) mask)
                {
                    const Float4 vk0 = four (k[0]), vk1 = four (k[1]), vk2 = four (k[2]), vk3 = four (k[3]);
                    const Float4 vk4 = four (k[4]), vk5 = four (k[5]), vk6 = four (k[6]), vk7 = four (k[7]);
                    const Float4 vgain = four (gain);
                    const float* d = ringData + base0;
                    int i = a;
                    for (; i + 3 <= endIdx; i += 4, d += 4)
                    {
                        alignas (16) float w4[4];
                        for (int j = 0; j < 4; ++j)
                        {
                            w4[j] = 0.5f + 0.5f * c;
                            const float nc = c * dc - s * ds;
                            s = s * dc + c * ds;
                            c = nc;
                        }
                        Float4 vx = load4 (d)     * vk0 + load4 (d + 1) * vk1;
                        vx       += load4 (d + 2) * vk2 + load4 (d + 3) * vk3;
                        vx       += load4 (d + 4) * vk4 + load4 (d + 5) * vk5;
                        vx       += load4 (d + 6) * vk6 + load4 (d + 7) * vk7;
                        store4 (out + i, load4 (out + i) + vgain * load4 (w4) * vx);
                    }
                    for (; i <= endIdx; ++i, ++d)
                    {
                        const float w = 0.5f + 0.5f * c;
                        const Float4 p = load4 (d) * kLo + load4 (d + 4) * kHi;
                        const float x = (lane (p, 0) + lane (p, 1)) + (lane (p, 2) + lane (p, 3));
                        out[i] += gain * w * x;
                        const float nc = c * dc - s * ds;
                        s = s * dc + c * ds;
                        c = nc;
                    }
                }
                else
                {
                    for (int i = a; i <= endIdx; ++i)
                    {
                        const float w = 0.5f + 0.5f * c;
                        const float* d = ringData + (size_t) ((whole - 3) & mask);
                        const Float4 p = load4 (d) * kLo + load4 (d + 4) * kHi;
                        const float x = (lane (p, 0) + lane (p, 1)) + (lane (p, 2) + lane (p, 3));
                        out[i] += gain * w * x;
                        const float nc = c * dc - s * ds;
                        s = s * dc + c * ds;
                        c = nc;
                        ++whole;
                    }
                }
            }
            else
            {
                const float rate = grain.rate;
                for (int i = a; i <= endIdx; ++i)
                {
                    const float w = 0.5f + 0.5f * c;
                    const auto whole = (int64_t) std::floor (position);
                    const float* k = SampleRing::kernel ((float) (position - (double) whole));
                    const float x = ring.readAt (whole, k);
                    out[i] += gain * w * x;
                    const float nc = c * dc - s * ds;
                    s = s * dc + c * ds;
                    c = nc;
                    position += rate;
                }
            }
        };
        run (first, juce::jmin (last, centre - 1), grain.left);
        run (juce::jmax (first, centre), last, grain.right);
    }
}

void PsolaVoice::mixStereo (const SampleRing& leftRing, const SampleRing& rightRing, double t0, float* outL, float* outR, int n) noexcept
{
    using namespace st::dsp;
    const double lastReadable = (double) std::min (leftRing.end(), rightRing.end()) - 5.0;
    const float* const dataL = leftRing.rawData();
    const float* const dataR = rightRing.rawData();
    const int64_t mask = leftRing.ringMask();
    for (int g = numGrains; --g >= 0;)
    {
        const Grain& grain = grains[(size_t) g];
        const double end = grain.time + grain.right;
        if (end <= t0) { remove (g); continue; }

        const int first = juce::jmax (0, (int) std::ceil (grain.time - grain.left - t0));
        const int last = juce::jmin (n - 1, (int) std::floor (end - t0));
        const int centre = (int) std::ceil (grain.time - t0);
        const bool steady = juce::exactlyEqual (grain.rate, 1.0f);

        auto run = [&] (int a, int b, float half)
        {
            if (b < a) return;
            double position = grain.source + (t0 + a - grain.time) * grain.rate;
            if (position > lastReadable) return;
            int endIdx = b;
            if (position + (double) (b - a) * grain.rate > lastReadable)
            {
                endIdx = juce::jmin (b, a + (int) std::floor ((lastReadable - position) / grain.rate));
                while (endIdx > a && position + (double) (endIdx - a) * grain.rate > lastReadable) --endIdx;
                while (endIdx < b && position + (double) (endIdx + 1 - a) * grain.rate <= lastReadable) ++endIdx;
            }
            const double step = kPi / half;
            const double angle = (t0 + a - grain.time) * step;
            float c = (float) std::cos (angle), s = (float) std::sin (angle);
            const float dc = (float) std::cos (step), ds = (float) std::sin (step);
            const float gain = grain.gain;

            if (steady)
            {
                auto whole = (int64_t) std::floor (position);
                const float* k = SampleRing::kernel ((float) (position - (double) whole));
                const Float4 kLo = load4 (k), kHi = load4 (k + 4);
                const size_t base0 = (size_t) ((whole - 3) & mask);
                const int count = endIdx - a + 1;
                if (base0 + (size_t) (count - 1) <= (size_t) mask)
                {
                    const Float4 vk0 = four (k[0]), vk1 = four (k[1]), vk2 = four (k[2]), vk3 = four (k[3]);
                    const Float4 vk4 = four (k[4]), vk5 = four (k[5]), vk6 = four (k[6]), vk7 = four (k[7]);
                    const Float4 vgain = four (gain);
                    const float* dL = dataL + base0;
                    const float* dR = dataR + base0;
                    int i = a;
                    for (; i + 3 <= endIdx; i += 4, dL += 4, dR += 4)
                    {
                        alignas (16) float w4[4];
                        for (int j = 0; j < 4; ++j)
                        {
                            w4[j] = 0.5f + 0.5f * c;
                            const float nc = c * dc - s * ds;
                            s = s * dc + c * ds;
                            c = nc;
                        }
                        const Float4 vgw = vgain * load4 (w4);
                        Float4 vxL = load4 (dL)     * vk0 + load4 (dL + 1) * vk1;
                        vxL       += load4 (dL + 2) * vk2 + load4 (dL + 3) * vk3;
                        vxL       += load4 (dL + 4) * vk4 + load4 (dL + 5) * vk5;
                        vxL       += load4 (dL + 6) * vk6 + load4 (dL + 7) * vk7;
                        Float4 vxR = load4 (dR)     * vk0 + load4 (dR + 1) * vk1;
                        vxR       += load4 (dR + 2) * vk2 + load4 (dR + 3) * vk3;
                        vxR       += load4 (dR + 4) * vk4 + load4 (dR + 5) * vk5;
                        vxR       += load4 (dR + 6) * vk6 + load4 (dR + 7) * vk7;
                        store4 (outL + i, load4 (outL + i) + vgw * vxL);
                        store4 (outR + i, load4 (outR + i) + vgw * vxR);
                    }
                    for (; i <= endIdx; ++i, ++dL, ++dR)
                    {
                        const float gw = gain * (0.5f + 0.5f * c);
                        const Float4 pL = load4 (dL) * kLo + load4 (dL + 4) * kHi;
                        const Float4 pR = load4 (dR) * kLo + load4 (dR + 4) * kHi;
                        outL[i] += gw * ((lane (pL, 0) + lane (pL, 1)) + (lane (pL, 2) + lane (pL, 3)));
                        outR[i] += gw * ((lane (pR, 0) + lane (pR, 1)) + (lane (pR, 2) + lane (pR, 3)));
                        const float nc = c * dc - s * ds;
                        s = s * dc + c * ds;
                        c = nc;
                    }
                }
                else
                {
                    for (int i = a; i <= endIdx; ++i)
                    {
                        const float gw = gain * (0.5f + 0.5f * c);
                        const size_t base = (size_t) ((whole - 3) & mask);
                        const Float4 pL = load4 (dataL + base) * kLo + load4 (dataL + base + 4) * kHi;
                        const Float4 pR = load4 (dataR + base) * kLo + load4 (dataR + base + 4) * kHi;
                        outL[i] += gw * ((lane (pL, 0) + lane (pL, 1)) + (lane (pL, 2) + lane (pL, 3)));
                        outR[i] += gw * ((lane (pR, 0) + lane (pR, 1)) + (lane (pR, 2) + lane (pR, 3)));
                        const float nc = c * dc - s * ds;
                        s = s * dc + c * ds;
                        c = nc;
                        ++whole;
                    }
                }
            }
            else
            {
                const float rate = grain.rate;
                for (int i = a; i <= endIdx; ++i)
                {
                    const float gw = gain * (0.5f + 0.5f * c);
                    const auto whole = (int64_t) std::floor (position);
                    const float* k = SampleRing::kernel ((float) (position - (double) whole));
                    outL[i] += gw * leftRing.readAt (whole, k);
                    outR[i] += gw * rightRing.readAt (whole, k);
                    const float nc = c * dc - s * ds;
                    s = s * dc + c * ds;
                    c = nc;
                    position += rate;
                }
            }
        };
        run (first, juce::jmin (last, centre - 1), grain.left);
        run (juce::jmax (first, centre), last, grain.right);
    }
}

} // namespace stvox
