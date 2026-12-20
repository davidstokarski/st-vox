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
    for (int i = 0; i < n; ++i)
    {
        const auto w = (size_t) (pos & mask);
        data[w] = x[i];
        if (w < kGuard) data[size + w] = x[i];
        ++pos;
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
    turned.assign ((size_t) most + 8, 0.0f);
    prefix.assign ((size_t) most + 1, 0.0f);
    nsdf.assign ((size_t) most, 0.0f);
    setLowLatency (lowLatency);
    reset();
}

void PitchTracker::setLowLatency (bool l) noexcept
{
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
    frameCount = 1;            // an unvoiced frame at time 0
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

void PitchTracker::analyse() noexcept
{
    // the newest `total` samples, decimated; every lag compares two windows placed symmetrically around the centre
    const int total = window + maxLag + 2;
    const int64_t start = low.end() - (int64_t) (total - 1) * decimation - 1;
    const double centre = (double) start + 0.5 * (double) (total - 1) * decimation;
    const Frame last = latest();
    Frame f;
    f.time = centre;

    auto push = [&] { frames[(size_t) (frameCount & (kFrames - 1))] = f; ++frameCount; };
    if (start < 0) { push(); return; }

    double energy = 0.0;
    prefix[0] = 0.0f;
    dark.copy (start, decimation, work.data(), total);
    for (int i = 0; i < total; ++i)
    {
        const float s = work[(size_t) i];
        turned[(size_t) (total - 1 - i)] = s;
        energy += (double) s * s;
        prefix[(size_t) i + 1] = (float) energy;
    }
    if (energy / total < 1.0e-7) { push(); return; }        // -70 dB: silence

    const int from = juce::jmax (2, minLag - 2);
    correlateAll (total, from);

    // the first peak that is almost as high as the highest one (the peak of the last frame's period gets a small bonus)
    const float lastLag = last.period / (float) decimation;
    auto bonus = [&] (int lag) { return last.period > 0.0f && std::abs ((float) lag - lastLag) < 0.12f * lastLag ? 0.06f : 0.0f; };
    auto isPeak = [&] (int lag) { return nsdf[(size_t) lag] > 0.0f && nsdf[(size_t) lag] >= nsdf[(size_t) lag - 1] && nsdf[(size_t) lag] > nsdf[(size_t) lag + 1]; };
    float highest = 0.0f;
    for (int lag = from + 1; lag < maxLag; ++lag)
        if (isPeak (lag)) highest = juce::jmax (highest, nsdf[(size_t) lag] + bonus (lag));
    const float needed = last.period > 0.0f ? 0.5f : 0.68f;
    if (highest < needed) { f.clarity = highest; push(); return; }

    int best = 0;
    for (int lag = from + 1; lag < maxLag && best == 0; ++lag)
        if (isPeak (lag) && nsdf[(size_t) lag] + bonus (lag) >= 0.9f * highest) best = lag;
    if (best == 0) { push(); return; }

    // refine on the full-rate signal
    const float coarse = [&]
    {
        const float a = nsdf[(size_t) best - 1], b = nsdf[(size_t) best], c = nsdf[(size_t) best + 1];
        const float d = a - 2.0f * b + c;
        return (float) best + (std::abs (d) > 1.0e-9f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / d) : 0.0f);
    }();
    float period = coarse * (float) decimation;
    if (decimation > 1)
    {
        const int guess = juce::roundToInt (period);
        const int half = juce::jlimit ((int) (fs * 0.004), (int) (fs * 0.0125), guess);       // half the comparison window
        const int range = juce::jmax (2, decimation / 2 + 1);
        const int step = juce::jmax (1, decimation / 2);
        float values[40] {};
        int top = 0;
        const int count = juce::jmin (39, 2 * range + 1);
        for (int i = 0; i < count; ++i)
        {
            const int lag = guess - range + i;
            const auto a = (int64_t) centre - lag / 2;
            values[i] = correlate (a, a + lag, half, step);
            if (values[i] > values[top]) top = i;
        }
        if (top > 0 && top < count - 1)
        {
            const float d = values[top - 1] - 2.0f * values[top] + values[top + 1];
            const float offset = std::abs (d) > 1.0e-12f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (values[top - 1] - values[top + 1]) / d) : 0.0f;
            period = (float) (guess - range + top) + offset;
        }
    }
    f.period = period;
    f.clarity = juce::jmin (1.0f, highest);
    push();
}

/** nsdf[lag] for every lag from `from` to maxLag: twice the product of two windows placed symmetrically around the centre,
    over their energies. Lags two apart move both windows by one sample in opposite directions, so four such lags read four
    neighbouring samples of `work` and, for the window that moves backwards, of `turned` (work from its end). Every lag is
    added up in the order of its samples, exactly as it would be on its own. */
template <int Quads>
void PitchTracker::correlateLags (int total, int lag) noexcept
{
    using namespace st::dsp;
    // lag + 2 k and lag + 2 k + 1 both start their left window at a - k and their right one at b + k and b + k + 1
    const int a = (total - window - lag) / 2;
    const float* left = turned.data() + (total - 1 - a);
    const float* right = work.data() + a + lag;
    Float4 even[Quads], odd[Quads];
    for (int q = 0; q < Quads; ++q) even[q] = odd[q] = four (0.0f);
    for (int j = 0; j < window; ++j)
        for (int q = 0; q < Quads; ++q)
        {
            // products on their own lines: rounded before they are added, as in a plain loop
            const Float4 l = load4 (left - j + 4 * q);
            const Float4 e = l * load4 (right + j + 4 * q);
            const Float4 o = l * load4 (right + j + 4 * q + 1);
            even[q] += e;
            odd[q] += o;
        }
    for (int k = 0; k < 4 * Quads; ++k)
        for (int i = 0; i < 2; ++i)
        {
            const int l = lag + 2 * k + i, wa = a - k, wb = wa + l;
            const float sum = lane ((i == 0 ? even : odd)[k / 4], k % 4);
            const float norm = prefix[(size_t) (wa + window)] - prefix[(size_t) wa] + prefix[(size_t) (wb + window)] - prefix[(size_t) wb];
            nsdf[(size_t) l] = norm > 1.0e-12f ? 2.0f * sum / norm : 0.0f;
        }
}

void PitchTracker::correlateAll (int total, int from) noexcept
{
    // pairs of lags share their left window; the last pair is maxLag - 1 and maxLag
    int lag = ((total - window - from) & 1) == 0 ? from - 1 : from;
    for (; lag + 31 <= maxLag; lag += 32) correlateLags<4> (total, lag);
    // what is left, with a few of the lags before it once more
    if (const int left = maxLag + 1 - lag; left > 16) { correlateLags<4> (total, maxLag - 31); }
    else if (left > 8) correlateLags<2> (total, maxLag - 15);
    else if (left > 0) correlateLags<1> (total, maxLag - 7);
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
    const double frontier = latest().time;         // pitch is known up to here; the newest frame stands in beyond it

    for (int guard = 0; guard < 64; ++guard)
    {
        const double from = track.empty() ? 0.0 : track.last().time;
        const bool wasVoiced = ! track.empty() && track.last().voiced;

        // what is the voice doing one step ahead?
        const double ahead = from + (wasVoiced ? (double) track.last().period : grid);
        if (ahead > (double) end) return;
        if (! lowLatency && ahead > frontier) return;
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
            // a voiced stretch begins: start on the strongest point of the first period
            const auto first = (int64_t) from + (int64_t) (grid * 0.3);
            if (first + period + 2 > end) return;
            int64_t peak = first;
            float most = -1.0f;
            for (int64_t i = first; i < first + period; ++i)
                if (const float v = std::abs (low.at (i)); v > most) { most = v; peak = i; }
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
        m.note = 69.0f + 12.0f * std::log2 ((float) fs / f.period / reference);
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
    // the grain at about 24 kHz
    const int step = juce::jmax (1, juce::roundToInt (fs / 24000.0));
    const int left = juce::jlimit (4, 510, (int) (m.left / (float) step)), right = juce::jlimit (4, 510, (int) (m.right / (float) step));
    const int lag = juce::jmax (2, juce::roundToInt (spacing / step)), size = left + right + 1;
    auto centre = (int64_t) std::llround (m.time);
    for (int i = 0; i < 4 && centre + (int64_t) right * step >= ring.end(); ++i) centre -= juce::jmax (1, (int) m.left);   // not recorded yet: one period earlier
    if (centre + (int64_t) right * step >= ring.end() || centre - (int64_t) left * step < 0) return balance;

    std::array<float, 1024> grain;
    float source = 1.0e-12f, sum = 0.0f;
    for (int i = 0; i < size; ++i)
    {
        const int j = i - left;
        const float x = ring.at (centre + (int64_t) j * step);
        const float w = 0.5f + 0.5f * std::cos (juce::MathConstants<float>::pi * (float) j / (float) (j < 0 ? left : right));
        grain[(size_t) i] = w * x;
        source += w * x * x;
    }
    // power of the grains laid over each other: their autocorrelation at every multiple of the spacing
    for (int shift = 0; shift < size; shift += lag)
    {
        float r = 0.0f;
        for (int i = shift; i < size; ++i) r += grain[(size_t) i] * grain[(size_t) (i - shift)];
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
    const double lastReadable = (double) ring.end() - 5.0;
    for (int g = numGrains; --g >= 0;)
    {
        const Grain& grain = grains[(size_t) g];
        const double end = grain.time + grain.right;
        if (end <= t0) { remove (g); continue; }

        const int first = juce::jmax (0, (int) std::ceil (grain.time - grain.left - t0));
        const int last = juce::jmin (n - 1, (int) std::floor (end - t0));
        const int centre = (int) std::ceil (grain.time - t0);

        auto run = [&] (int a, int b, float half)
        {
            if (b < a) return;
            // raised cosine, turned sample by sample
            const double step = st::dsp::kPi / half;
            const double angle = (t0 + a - grain.time) * step;
            float c = (float) std::cos (angle), s = (float) std::sin (angle);
            const float dc = (float) std::cos (step), ds = (float) std::sin (step);
            double position = grain.source + (t0 + a - grain.time) * grain.rate;
            const bool steady = juce::exactlyEqual (grain.rate, 1.0f);
            auto whole = (int64_t) std::floor (position);
            const float* k = SampleRing::kernel ((float) (position - (double) whole));
            for (int i = a; i <= b; ++i)
            {
                const float w = 0.5f + 0.5f * c;
                float x = 0.0f;
                if (position <= lastReadable)
                {
                    if (! steady)
                    {
                        whole = (int64_t) std::floor (position);
                        k = SampleRing::kernel ((float) (position - (double) whole));
                    }
                    x = ring.readAt (whole, k);
                }
                out[i] += grain.gain * w * x;
                const float nc = c * dc - s * ds;
                s = s * dc + c * ds;
                c = nc;
                position += grain.rate;
                ++whole;
            }
        };
        run (first, juce::jmin (last, centre - 1), grain.left);
        run (juce::jmax (first, centre), last, grain.right);
    }
}

} // namespace stvox
