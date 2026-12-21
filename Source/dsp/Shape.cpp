#include "Shape.h"
#include "Blocks.h"

namespace stvox
{

using namespace st::dsp;

//==============================================================================
// Targets
//==============================================================================
namespace
{
    /** Average spectrum of a produced lead vocal in 1/3-octave bands from 80 Hz: the long-term average of the human
        voice, brightened the way a finished mix is. */
    constexpr ShapeCurve kBase {
        -20.0f, -10.5f,  -5.5f,  -3.5f,  -1.8f,  -1.2f,  -1.5f,  -0.6f,    //  80 .. 400 Hz
         0.0f,  -1.2f,  -3.4f,  -5.4f,  -6.4f,  -7.4f,  -8.6f,  -9.4f,    // 500 .. 2.5 kHz
        -10.4f, -11.8f, -13.2f, -14.4f, -15.6f, -17.6f, -20.6f, -25.0f }; // 3.2 .. 16 kHz

    struct Point { float hz, db; };
    struct Target { const char* name; std::vector<Point> offsets; ShapeCurve curve; };

    float interpolate (const std::vector<Point>& points, double hz)
    {
        if (points.empty()) return 0.0f;
        if (hz <= points.front().hz) return points.front().db;
        for (size_t i = 1; i < points.size(); ++i)
            if (hz <= points[i].hz)
            {
                const double x = std::log (hz / points[i - 1].hz) / std::log ((double) points[i].hz / points[i - 1].hz);
                const double s = x * x * (3.0 - 2.0 * x);
                return points[i - 1].db + (float) s * (points[i].db - points[i - 1].db);
            }
        return points.back().db;
    }

    const std::vector<Target>& targets()
    {
        static const std::vector<Target> list = []
        {
            std::vector<Target> t {
                { "Balanced",   {}, {} },
                { "Airy",       { { 150, -1.5f }, { 700, 0.0f }, { 3000, 0.5f }, { 6000, 2.5f }, { 11000, 5.5f }, { 16000, 6.5f } }, {} },
                { "Bright Pop", { { 200, -2.5f }, { 500, -1.5f }, { 1500, 0.0f }, { 3500, 3.0f }, { 8000, 3.5f }, { 14000, 4.0f } }, {} },
                { "Forward",    { { 200, -1.5f }, { 700, 0.5f }, { 1600, 2.5f }, { 3200, 3.5f }, { 6000, 1.0f }, { 12000, 0.0f } }, {} },
                { "Warm",       { { 120, 1.5f }, { 280, 2.5f }, { 700, 1.0f }, { 2500, -1.0f }, { 6000, -2.0f }, { 14000, -2.5f } }, {} },
                { "Intimate",   { { 120, 3.0f }, { 260, 2.0f }, { 800, -1.0f }, { 2500, -0.5f }, { 7000, 1.5f }, { 13000, 3.0f } }, {} },
                { "Broadcast",  { { 100, 4.0f }, { 180, 3.0f }, { 400, -2.0f }, { 1000, -1.0f }, { 3500, 2.5f }, { 8000, 1.0f }, { 14000, 0.0f } }, {} },
                { "Rap",        { { 120, 1.0f }, { 220, 0.5f }, { 450, -2.5f }, { 1500, 1.0f }, { 4000, 3.0f }, { 9000, 2.0f }, { 14000, 1.0f } }, {} },
                { "Vintage",    { { 120, -3.0f }, { 300, 0.5f }, { 900, 2.0f }, { 2500, 1.0f }, { 5000, -2.5f }, { 9000, -6.0f }, { 14000, -10.0f } }, {} } };
            for (auto& x : t)
                for (int b = 0; b < shapebands::count; ++b)
                    x.curve[(size_t) b] = kBase[(size_t) b] + interpolate (x.offsets, shapebands::freq (b));
            return t;
        }();
        return list;
    }

    /** Bands between 200 Hz and 5 kHz set the level two curves are compared at. */
    float levelDifference (const ShapeCurve& a, const ShapeCurve& b) noexcept
    {
        float sum = 0.0f, count = 0.0f;
        for (int i = 4; i <= 18; ++i) { sum += a[(size_t) i] - b[(size_t) i]; count += 1.0f; }
        return sum / count;
    }
}

int ShapeTargets::count() noexcept { return (int) targets().size(); }
const char* ShapeTargets::name (int i) noexcept { return targets()[(size_t) juce::jlimit (0, count() - 1, i)].name; }
const ShapeCurve& ShapeTargets::curve (int i) noexcept { return targets()[(size_t) juce::jlimit (0, count() - 1, i)].curve; }

ShapeCurve ShapeTargets::fitted (int index, const ShapeCurve& measured) noexcept
{
    auto c = curve (index);
    const float d = levelDifference (measured, c);
    for (auto& v : c) v += d;
    return c;
}

//==============================================================================
ShapeCurve Shape::correction (const ShapeCurve& voice, bool known, const Params& p) noexcept
{
    ShapeCurve out {};
    if (known)
    {
        const auto target = ShapeTargets::fitted (p.target, voice);
        const float loudest = *std::max_element (voice.begin(), voice.end());
        ShapeCurve raw {};
        for (int b = 0; b < shapebands::count; ++b)
        {
            float d = target[(size_t) b] - voice[(size_t) b];
            // nothing is boosted where the voice has nothing: below its lowest note there is only rumble
            if (d > 0.0f)
            {
                const float presence = juce::jlimit (0.0f, 1.0f, (voice[(size_t) b] - loudest + 48.0f) / 14.0f);
                const float bottom = juce::jlimit (0.0f, 1.0f, (float) (b - 1) / 4.0f);
                d *= presence * (b < 5 ? bottom : 1.0f);
            }
            raw[(size_t) b] = d;
        }
        // a broad correction, not a fingerprint: smooth over the neighbours
        for (int b = 0; b < shapebands::count; ++b)
        {
            float sum = 0.0f, weight = 0.0f;
            for (int o = -2; o <= 2; ++o)
            {
                const int i = b + o;
                if (i < 0 || i >= shapebands::count) continue;
                const float w = o == 0 ? 1.0f : std::abs (o) == 1 ? 0.7f : 0.25f;
                sum += w * raw[(size_t) i];
                weight += w;
            }
            out[(size_t) b] = juce::jlimit (-12.0f, 12.0f, 0.85f * p.amount * sum / weight);
        }
    }
    for (int b = 0; b < shapebands::count; ++b)
    {
        const float octaves = (float) std::log2 (shapebands::freq (b) / 1000.0);
        out[(size_t) b] += p.tiltDb * juce::jlimit (-1.0f, 1.0f, octaves / 3.0f);       // the full tilt three octaves away
    }
    return out;
}

float Shape::curveAt (const ShapeCurve& c, double hz) noexcept
{
    const double x = juce::jlimit (0.0, (double) shapebands::count - 1.0, 3.0 * std::log2 (juce::jmax (1.0, hz) / 80.0));
    const int i = juce::jlimit (0, shapebands::count - 2, (int) x);
    const float t = (float) (x - i);
    const float a = c[(size_t) juce::jmax (0, i - 1)], b = c[(size_t) i], d = c[(size_t) i + 1], e = c[(size_t) juce::jmin (shapebands::count - 1, i + 2)];
    const float m1 = 0.5f * (d - a), m2 = 0.5f * (e - b);
    const float t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * b + (t3 - 2 * t2 + t) * m1 + (-2 * t3 + 3 * t2) * d + (t3 - t2) * m2;
}

//==============================================================================
void Shape::prepare (double sampleRate, int maxBlock)
{
    juce::ignoreUnused (maxBlock);
    fs = sampleRate;
    usable = 0;
    while (usable < shapebands::count && shapebands::freq (usable) < fs * 0.42) ++usable;

    for (auto& f : filters) f.prepare (2);
    for (int b = 0; b < usable; ++b)
    {
        listeners[(size_t) b].prepare (1);
        listeners[(size_t) b].setParameters (BiquadType::bandPass, fs, shapebands::freq (b), 4.318);
    }

    // How much does a 1 dB bell at band j move band i? The inverse of that matrix turns a wanted curve into bell gains.
    {
        const int n = usable;
        std::vector<std::vector<double>> m ((size_t) n, std::vector<double> ((size_t) (2 * n), 0.0));
        for (int j = 0; j < n; ++j)
        {
            const auto c = BiquadCoeffs::design (BiquadType::peak, fs, shapebands::freq (j), kBellQ, 5.0);
            for (int i = 0; i < n; ++i)
                m[(size_t) i][(size_t) j] = 20.0 * std::log10 (c.magnitude (shapebands::freq (i), fs)) / 5.0;
            m[(size_t) j][(size_t) (n + j)] = 1.0;
        }
        for (int i = 0; i < n; ++i)
        {
            int pivot = i;
            for (int r = i + 1; r < n; ++r) if (std::abs (m[(size_t) r][(size_t) i]) > std::abs (m[(size_t) pivot][(size_t) i])) pivot = r;
            std::swap (m[(size_t) i], m[(size_t) pivot]);
            const double d = m[(size_t) i][(size_t) i];
            for (auto& v : m[(size_t) i]) v /= d;
            for (int r = 0; r < n; ++r)
            {
                if (r == i) continue;
                const double k = m[(size_t) r][(size_t) i];
                if (k != 0.0) for (int c = 0; c < 2 * n; ++c) m[(size_t) r][(size_t) c] -= k * m[(size_t) i][(size_t) c];
            }
        }
        for (auto& row : inverse) row.fill (0.0f);
        for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) inverse[(size_t) i][(size_t) j] = (float) m[(size_t) i][(size_t) (n + j)];
    }

    frameLength = juce::roundToInt (fs * 0.02);
    framesNeeded = 250;                          // 5 s of actual singing
    output.prepare (fs, 20.0);

    const int order = fs < 60000.0 ? 10 : fs < 120000.0 ? 11 : 12;
    stft.prepare (order, 2);
    plain.prepare (2, stft.getLatencySamples());
    plain.setDelay (stft.getLatencySamples());
    dynamicsMix.prepare (fs, 30.0);
    const int bins = stft.getNumBins();
    binBand.assign ((size_t) bins, 0);
    binWeight.assign ((size_t) bins, 0.0f);
    for (int k = 0; k < bins; ++k)
    {
        const double hz = k * fs / stft.getFftSize();
        const double p = hz <= 60.0 ? 0.0 : juce::jlimit (0.0, (double) kDynBands - 1.001, std::log (hz / 60.0) / std::log (300.0) * (kDynBands - 1));
        binBand[(size_t) k] = (int) p;
        binWeight[(size_t) k] = (float) (p - std::floor (p));
    }
    const double hopMs = 1000.0 * stft.getHopSize() / fs;
    frameAttack  = (float) (1.0 - std::exp (-hopMs / 8.0));
    frameRelease = (float) (1.0 - std::exp (-hopMs / 70.0));
    meanCoeff    = (float) (1.0 - std::exp (-hopMs / 600.0));
    glide64      = 1.0f - std::exp (-64.0f / (float) (fs * 0.04));
    lastOutputDb = 1.0e9f;
    for (int o = -5; o <= 5; ++o)
        nbWeights[(size_t) (o + 5)] = o == 0 ? 0.0f : 1.0f / (1.0f + 0.35f * std::abs ((float) o));
    for (int b = 0; b < kDynBands; ++b)
    {
        const float hz = (float) dynamicsFreq (b);
        dynNarrow[(size_t) b]     = 0.75f * juce::jlimit (0.0f, 1.0f, (hz - 800.0f) / 1200.0f);
        dynSurgeScale[(size_t) b] = hz < 220.0f ? 0.2f : 0.5f;
        float wsum = 0.0f;
        for (int o = -5; o <= 5; ++o)
        {
            const int i = b + o;
            if (o != 0 && i >= 0 && i < kDynBands) wsum += nbWeights[(size_t) (o + 5)];
        }
        nbInvWeightSum[(size_t) b] = wsum > 0.0f ? 1.0f / wsum : 0.0f;
    }
    reset();
}

void Shape::reset() noexcept
{
    for (auto& f : filters) f.reset();
    for (auto& f : listeners) f.reset();
    stft.reset();
    plain.reset();
    spectralRunning = false;
    dynamicsMix.setCurrentAndTarget (dynamicsMix.getTarget());
    dynGain.fill (0.0f);
    dynMean.fill (-70.0f);
    for (auto& m : meterDynamics) m = 0.0f;
    designAgain = true;
    gains = {};
    designed.fill (1000.0f);
    sinceDesign = 0;
    output.setCurrentAndTarget (output.getTarget());
    if (analysing.exchange (false)) heard = 0.0f;
}

void Shape::setSpectral (bool s) noexcept { spectral = s; }

void Shape::setMeasured (const ShapeCurve& c) noexcept
{
    for (int b = 0; b < shapebands::count; ++b) profile[(size_t) b].store (c[(size_t) b]);
    known = true;
    ++version;
}

void Shape::clearMeasured() noexcept { known = false; ++version; }

ShapeCurve Shape::measured() const noexcept
{
    ShapeCurve c;
    for (int b = 0; b < shapebands::count; ++b) c[(size_t) b] = profile[(size_t) b].load();
    return c;
}

//==============================================================================
void Shape::analyse (float* const* x, int nc, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        float s = x[0][i];
        if (nc > 1) s = 0.5f * (s + x[1][i]);
        frameEnergy += (double) s * s;
        for (int b = 0; b < usable; ++b)
        {
            const double y = listeners[(size_t) b].processSample (0, s);
            framePower[(size_t) b] += y * y;
        }
        if (++frameFill < frameLength) continue;

        // only frames in which somebody sings count: above -55 dB and within 26 dB of the loudest
        frameFill = 0;
        const double level = frameEnergy / frameLength;
        loudest = juce::jmax (level, loudest * 0.9995);
        if (level > 3.2e-6 && level > loudest * 0.0025)
        {
            // every frame weighs by the square root of its power: loud notes count more, but don't decide alone
            const double w = 1.0 / std::sqrt (level);
            for (int b = 0; b < usable; ++b) totalPower[(size_t) b] += framePower[(size_t) b] / frameLength * w;
            ++framesHeard;
            heard = juce::jmin (1.0f, (float) framesHeard / (float) framesNeeded);
        }
        frameEnergy = 0.0;
        framePower.fill (0.0);
        if (framesHeard >= framesNeeded) { finishAnalysis(); return; }
    }
}

void Shape::finishAnalysis() noexcept
{
    ShapeCurve c;
    for (int b = 0; b < shapebands::count; ++b)
        c[(size_t) b] = b < usable ? (float) (10.0 * std::log10 (totalPower[(size_t) b] / framesHeard + 1.0e-14)) : -90.0f;
    const float top = *std::max_element (c.begin(), c.end());
    for (auto& v : c) v -= top;                  // only the shape is kept
    setMeasured (c);
    analysing = false;
    finished = true;
}

void Shape::designFilters (const Params& p) noexcept
{
    const auto want = correction (measured(), known.load(), p);
    for (int i = 0; i < usable; ++i)
    {
        float g = 0.0f;
        if (p.on) for (int j = 0; j < usable; ++j) g += inverse[(size_t) i][(size_t) j] * want[(size_t) j];
        goals[(size_t) i] = juce::jlimit (-18.0f, 18.0f, g);
    }

    // what the curve does to the level of this voice (or of a typical one), given back
    const auto voice = known.load() ? measured() : ShapeTargets::curve (0);
    double before = 1.0e-12, after = 1.0e-12;
    for (int b = 1; b < usable; ++b)
    {
        const double power = std::pow (10.0, 0.1 * voice[(size_t) b]);
        before += power;
        after += power * std::pow (10.0, 0.1 * (p.on ? want[(size_t) b] : 0.0f));
    }
    levelMatch = juce::jlimit (0.4f, 2.5f, (float) std::sqrt (before / after));
}

//==============================================================================
void Shape::spectralFrame (StftProcessor& s, int nc) noexcept
{
    const int bins = s.getNumBins();
    const int half = bins - 1;
    const float norm = s.getSineNormalisation();
    alignas (16) std::array<float, kDynBands> power {};
    for (int c = 0; c < nc; ++c)
    {
        const float* re = s.getSplitRe (c);
        const float* im = s.getSplitIm (c);
        int k = 1;
        for (; k + 4 <= half; k += 4)
        {
            const Float4 vr = load4 (re + k), vi = load4 (im + k);
            alignas (16) float e4[4];
            store4 (e4, vr * vr + vi * vi);
            for (int j = 0; j < 4; ++j)
            {
                const int b = binBand[(size_t) (k + j)];
                const float w = binWeight[(size_t) (k + j)];
                const float e = e4[j];
                power[(size_t) b]     += (1.0f - w) * e;
                power[(size_t) b + 1] += w * e;
            }
        }
        for (; k < half; ++k)
        {
            const float e = re[k] * re[k] + im[k] * im[k];
            const int b = binBand[(size_t) k];
            const float w = binWeight[(size_t) k];
            power[(size_t) b]     += (1.0f - w) * e;
            power[(size_t) b + 1] += w * e;
        }
        // Nyquist bin (k = half) lives in im[0]
        {
            const float e = im[0] * im[0];
            const int b = binBand[(size_t) half];
            const float w = binWeight[(size_t) half];
            power[(size_t) b]     += (1.0f - w) * e;
            power[(size_t) b + 1] += w * e;
        }
    }
    // Narrow levels find resonances; broad ones (two thirds of an octave) follow the balance without being fooled by
    // single harmonics wandering from band to band.
    alignas (16) std::array<float, kDynBands> level, broad, broadPow;
    const float scale = norm * norm / (float) nc;
    for (int b = 0; b < kDynBands; ++b)
    {
        float sum = power[(size_t) b];
        if (b >= 1) sum += power[(size_t) (b - 1)];
        if (b + 1 < kDynBands) sum += power[(size_t) (b + 1)];
        if (b >= 2) sum += 0.5f * power[(size_t) (b - 2)];
        if (b + 2 < kDynBands) sum += 0.5f * power[(size_t) (b + 2)];
        broadPow[(size_t) b] = 0.25f * sum;
    }
    {
        const Float4 vScale = four (scale), vEps = four (1.0e-12f), vHalf = four (0.5f), vFloor = four (kMinusInfDb);
        for (int b = 0; b < kDynBands; b += 4)
        {
            const Float4 l = larger (vFloor, vHalf * quickGainToDb (load4 (power.data() + b) * vScale + vEps));
            const Float4 br = larger (vFloor, vHalf * quickGainToDb (load4 (broadPow.data() + b) * vScale + vEps));
            store4 (level.data() + b, l);
            store4 (broad.data() + b, br);
        }
    }

    for (int b = 0; b < kDynBands; ++b)
    {
        // what the neighbourhood (about an octave and a half around) suggests this band should be
        float sum = 0.0f;
        const int lo = juce::jmax (0, b - 5);
        const int hi = juce::jmin (kDynBands - 1, b + 5);
        for (int i = lo; i <= hi; ++i)
            sum += nbWeights[(size_t) (i - b + 5)] * level[(size_t) i];

        auto& mean = dynMean[(size_t) b];
        const float br = broad[(size_t) b];
        if (br > -80.0f) mean += (br > mean ? 1.6f : 1.0f) * meanCoeff * (br - mean);
        const float resonance = level[(size_t) b] - sum * nbInvWeightSum[(size_t) b] - 3.0f;
        const float surge = br - mean - 4.0f;
        const float over = dynNarrow[(size_t) b] * juce::jmax (0.0f, resonance) + dynSurgeScale[(size_t) b] * juce::jmax (0.0f, surge);
        const float goal = level[(size_t) b] > -72.0f ? -juce::jmin (14.0f, over * 1.1f) * dynamicsAmount : 0.0f;
        auto& g = dynGain[(size_t) b];
        g += (goal < g ? frameAttack : frameRelease) * (goal - g);
    }
    // hand back what was taken on average, so that Dynamics evens out instead of getting quieter
    Float4 vTaken = four (0.0f), vTotal = four (0.0f);
    const Float4 vTwo = four (2.0f);
    for (int b = 0; b < kDynBands; b += 4)
    {
        const Float4 vp = load4 (power.data() + b);
        vTaken += vp * quickDbToGain (vTwo * load4 (dynGain.data() + b));
        vTotal += vp;
    }
    const float taken = (lane (vTaken, 0) + lane (vTaken, 1)) + (lane (vTaken, 2) + lane (vTaken, 3));
    const float total = 1.0e-12f + (lane (vTotal, 0) + lane (vTotal, 1)) + (lane (vTotal, 2) + lane (vTotal, 3));
    const float makeUp = juce::jlimit (0.0f, 6.0f, -powerToDb (taken / total + 1.0e-6f));

    std::array<float, kDynBands> baseDb, slopeDb;
    for (int b = 0; b < kDynBands; ++b)
    {
        meterDynamics[(size_t) b].store (dynGain[(size_t) b], std::memory_order_relaxed);
        baseDb[(size_t) b] = dynGain[(size_t) b] + makeUp;
    }
    for (int b = 0; b < kDynBands - 1; ++b)
        slopeDb[(size_t) b] = dynGain[(size_t) (b + 1)] - dynGain[(size_t) b];
    slopeDb[kDynBands - 1] = 0.0f;

    // DC (k = 0) and Nyquist (k = half)
    const float gDc  = fastDbToGain (baseDb[(size_t) binBand[0]]    + binWeight[0]    * slopeDb[(size_t) binBand[0]]);
    const float gNyq = fastDbToGain (baseDb[(size_t) binBand[(size_t) half]] + binWeight[(size_t) half] * slopeDb[(size_t) binBand[(size_t) half]]);
    float* re0 = s.getSplitRe (0);
    float* im0 = s.getSplitIm (0);
    re0[0] *= gDc;
    im0[0] *= gNyq;
    if (nc > 1)
    {
        float* re1 = s.getSplitRe (1);
        float* im1 = s.getSplitIm (1);
        re1[0] *= gDc;
        im1[0] *= gNyq;
        int k = 1;
        for (; k + 4 <= half; k += 4)
        {
            alignas (16) float db4[4];
            for (int j = 0; j < 4; ++j)
            {
                const int b = binBand[(size_t) (k + j)];
                db4[j] = baseDb[(size_t) b] + binWeight[(size_t) (k + j)] * slopeDb[(size_t) b];
            }
            const Float4 vg = quickDbToGain (load4 (db4));
            store4 (re0 + k, load4 (re0 + k) * vg);
            store4 (im0 + k, load4 (im0 + k) * vg);
            store4 (re1 + k, load4 (re1 + k) * vg);
            store4 (im1 + k, load4 (im1 + k) * vg);
        }
        for (; k < half; ++k)
        {
            const int b = binBand[(size_t) k];
            const float g = fastDbToGain (baseDb[(size_t) b] + binWeight[(size_t) k] * slopeDb[(size_t) b]);
            re0[k] *= g; im0[k] *= g;
            re1[k] *= g; im1[k] *= g;
        }
    }
    else
    {
        int k = 1;
        for (; k + 4 <= half; k += 4)
        {
            alignas (16) float db4[4];
            for (int j = 0; j < 4; ++j)
            {
                const int b = binBand[(size_t) (k + j)];
                db4[j] = baseDb[(size_t) b] + binWeight[(size_t) (k + j)] * slopeDb[(size_t) b];
            }
            const Float4 vg = quickDbToGain (load4 (db4));
            store4 (re0 + k, load4 (re0 + k) * vg);
            store4 (im0 + k, load4 (im0 + k) * vg);
        }
        for (; k < half; ++k)
        {
            const int b = binBand[(size_t) k];
            const float g = fastDbToGain (baseDb[(size_t) b] + binWeight[(size_t) k] * slopeDb[(size_t) b]);
            re0[k] *= g; im0[k] *= g;
        }
    }
}

void Shape::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    if (const int c = command.exchange (0); c != 0)
    {
        analysing = c == 1;
        heard = 0.0f;
        frameEnergy = 0.0;
        loudest = 0.0;
        frameFill = framesHeard = 0;
        framePower.fill (0.0);
        totalPower.fill (0.0);
        if (c == 1) for (auto& f : listeners) f.reset();
    }
    if (analysing.load (std::memory_order_relaxed)) analyse (x, nc, n);

    // the correction curve: new goals when anything changed, then glide there
    const uint32_t v = version.load (std::memory_order_relaxed);
    if (designAgain || v != lastVersion || p.on != lastParams.on || ! juce::exactlyEqual (p.amount, lastParams.amount) || ! juce::exactlyEqual (p.tiltDb, lastParams.tiltDb) || p.target != lastParams.target)
    {
        lastVersion = v;
        designAgain = false;
        lastParams = p;
        designFilters (p);
    }
    const float glide = n == kBlock ? glide64 : 1.0f - std::exp (-(float) n / (float) (fs * 0.04));
    Biquad* activeFilters[shapebands::count];
    int numActive = 0;
    for (int b = 0; b < usable; ++b)
    {
        auto& g = gains[(size_t) b];
        const float goal = goals[(size_t) b];
        g += glide * (goal - g);
        if (std::abs (goal - g) < 0.002f) g = goal;
        const bool flat = std::abs (g) < 0.003f && std::abs (goal) < 0.003f;
        if (flat) { if (! juce::exactlyEqual (designed[(size_t) b], 0.0f)) { designed[(size_t) b] = 0.0f; filters[(size_t) b].reset(); } continue; }
        if (! juce::exactlyEqual (g, designed[(size_t) b]))
        {
            designed[(size_t) b] = g;
            filters[(size_t) b].setParameters (BiquadType::peak, fs, shapebands::freq (b), kBellQ, g);
        }
        activeFilters[numActive++] = &filters[(size_t) b];
    }
    if (numActive > 0)
    {
        if (nc > 1) Biquad::processCascade (activeFilters, numActive, x[0], x[1], n);
        else        Biquad::processCascade (activeFilters, numActive, x[0], n, 0);
    }

    if (spectral)
    {
        const bool wanted = p.on && p.dynamics > 0.0005f;
        dynamicsAmount = p.dynamics;
        if (wanted && ! spectralRunning)
        {
            // the spectral stage has to fill up before it may be heard
            spectralRunning = true;
            stft.reset();
            dynGain.fill (0.0f);
            sinceDesign = stft.getFftSize() * 2;
        }
        sinceDesign = juce::jmax (0, sinceDesign - n);
        dynamicsMix.setTarget (wanted && sinceDesign == 0 ? 1.0f : 0.0f);
        if (! wanted && spectralRunning && dynamicsMix.getCurrent() <= 0.0f)
        {
            spectralRunning = false;
            for (auto& m : meterDynamics) m = 0.0f;
        }

        alignas (16) float wet[2][kBlock];
        if (spectralRunning)
        {
            for (int c = 0; c < nc; ++c) std::copy_n (x[c], n, wet[c]);
            float* io[2] { wet[0], wet[1] };
            stft.processSplit (io, nc, nullptr, 0, n, false, [this, nc] (StftProcessor& s) { spectralFrame (s, nc); });
        }
        for (int c = 0; c < nc; ++c) plain.processChannel (c, x[c], n);
        plain.advance (n);
        if (spectralRunning)
        {
            if (! dynamicsMix.isSmoothing())
            {
                const float m = dynamicsMix.getCurrent();
                if (juce::exactlyEqual (m, 1.0f))
                    for (int c = 0; c < nc; ++c) std::copy_n (wet[c], n, x[c]);
                else if (m > 0.0f)
                {
                    const Float4 vm = four (m);
                    for (int c = 0; c < nc; ++c)
                    {
                        float* dst = x[c];
                        const float* src = wet[c];
                        int i = 0;
                        for (; i + 4 <= n; i += 4)
                        {
                            const Float4 vx = load4 (dst + i);
                            store4 (dst + i, vx + vm * (load4 (src + i) - vx));
                        }
                        for (; i < n; ++i) dst[i] += m * (src[i] - dst[i]);
                    }
                }
            }
            else
            {
                Row mr;
                dynamicsMix.fillRamp (mr, n);
                for (int c = 0; c < nc; ++c)
                {
                    float* dst = x[c];
                    const float* src = wet[c];
                    int i = 0;
                    for (; i + 4 <= n; i += 4)
                    {
                        const Float4 vx = load4 (dst + i);
                        store4 (dst + i, vx + load4 (mr.v + i) * (load4 (src + i) - vx));
                    }
                    for (; i < n; ++i) dst[i] += mr[i] * (src[i] - dst[i]);
                }
            }
        }
        else dynamicsMix.skip (n);
    }
    else if (spectralRunning) { spectralRunning = false; for (auto& m : meterDynamics) m = 0.0f; }

    if (! juce::exactlyEqual (p.outputDb, lastOutputDb))
    {
        lastOutputDb = p.outputDb;
        cachedOutputGain = dbToGain (p.outputDb);
    }
    output.setTarget (p.on ? levelMatch * cachedOutputGain : 1.0f);
    applyGain (output, x, nc, n);
}

} // namespace stvox
