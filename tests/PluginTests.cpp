// ST Vox whole-plugin tests: transparency and latency in every routing, pitch tracking and correction, formants,
// harmonies (scale and MIDI), gate, Shape, de-esser, EQ, compressor, saturation, effects, limiter, processor stress,
// state, locks, presets, and editor snapshots (--snapshot <dir>).
//   --state-compat [parts]                       sessions of the released version (StateCompat.cpp; also in the normal run)
//   --render <in.wav> <out.wav> [id=value ...]   renders a file (latency compensated)
//   --voice <out.wav>                            writes the synthetic singer the tests use
//   --bench [scenarios] [--all]                  how well difficult voices are followed and transposed, in numbers (PitchBench.cpp)
//   --sing <scenario> <note> <in.wav> [<shift> <ideal.wav> <shifted.wav>]   one of them as recordings
//   --marks <in.wav> <out.csv> [tracking]        the pitch marks of a recording
//   --load [options]                             what the open window costs while it plays (options: st_load.h; --page <name> for one page, silent too)
//   --raster-cost                                what the parts of a display's picture cost, now and the plain way
//   --paint-profile                              where a frame of the window goes: drawing operations, the whole window, each component
#include <st_shell/testing/st_cards.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Voice.h"
#include "PitchBench.h"
#include "DisplayTests.h"
#include <st_shell/testing/st_test_app.h>
#include <map>
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_window.h>
#include <st_shell/testing/st_load.h>
#include <typeinfo>
#if ! JUCE_WINDOWS
 #include <cxxabi.h>
#endif

using namespace stvox;

int runSnapshots (int argc, char** argv);
int runStateCompat (const juce::StringArray& parts);       // StateCompat.cpp

/** GitHub's shared machines draw much slower than a desk computer; time limits are that much wider there. */
static double paintTimeSlack() { return juce::SystemStats::getEnvironmentVariable ("CI", {}).isNotEmpty() ? 3.0 : 1.0; }

namespace
{
int failures = 0;
void check (bool ok, const juce::String& what)
{
    if (! ok) { ++failures; std::cout << "  FAIL: " << what << "\n"; }
}

void setParam (StVoxProcessor& p, const juce::String& id, float plain)
{
    auto& prm = p.param (id);
    prm.setValueNotifyingHost (prm.convertTo0to1 (plain));
}

std::unique_ptr<StVoxProcessor> makeProcessor (double sr = 48000.0, int block = 512, int ins = 2, int outs = 2)
{
    auto p = std::make_unique<StVoxProcessor>();
    p->setPlayConfigDetails (ins, outs, sr, block);
    p->prepareToPlay (sr, block);
    return p;
}

/** Runs a buffer through the processor; returns the output with the reported latency taken off the front (same length). */
juce::AudioBuffer<float> run (StVoxProcessor& p, const juce::AudioBuffer<float>& in, int block = 512, juce::MidiBuffer midi = {}, bool compensate = true)
{
    p.applyPendingChanges();
    const int latency = compensate ? p.getLatencySamples() : 0, total = in.getNumSamples() + latency;
    juce::AudioBuffer<float> out (2, in.getNumSamples());
    out.clear();
    juce::AudioBuffer<float> buf (2, block);
    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        buf.setSize (2, n, false, false, true);
        buf.clear();
        const int have = juce::jlimit (0, n, in.getNumSamples() - pos);
        if (have > 0) for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, in, juce::jmin (c, in.getNumChannels() - 1), pos, have);
        juce::MidiBuffer part;
        part.addEvents (midi, pos, n, -pos);
        p.processBlock (buf, part);
        for (int i = 0; i < n; ++i)
            if (const int d = pos + i - latency; d >= 0 && d < out.getNumSamples())
                for (int c = 0; c < 2; ++c) out.setSample (c, d, buf.getSample (c, i));
    }
    return out;
}

float rmsDb (const juce::AudioBuffer<float>& b, int from, int to, int ch = 0)
{
    return juce::Decibels::gainToDecibels (b.getRMSLevel (ch, from, to - from), -200.0f);
}
float peakDb (const juce::AudioBuffer<float>& b, int from = 0)
{
    return juce::Decibels::gainToDecibels (b.getMagnitude (from, b.getNumSamples() - from), -200.0f);
}
/** Level of a - b relative to b. */
float nullDb (const juce::AudioBuffer<float>& a, const juce::AudioBuffer<float>& b, int from, int to, int ch = 0)
{
    double e = 0.0, r = 1.0e-20;
    for (int i = from; i < to; ++i)
    {
        const double d = a.getSample (ch, i) - b.getSample (ch, i);
        e += d * d;
        r += (double) b.getSample (ch, i) * b.getSample (ch, i);
    }
    return (float) (10.0 * std::log10 (e / r + 1.0e-20));
}
bool allFinite (const juce::AudioBuffer<float>& b)
{
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
            if (! std::isfinite (b.getSample (c, i))) return false;
    return true;
}

/** Pitch of a steady stretch as a MIDI note (autocorrelation over the whole stretch, parabolic peak). */
double noteOf (const juce::AudioBuffer<float>& b, int from, int to, double sr, double expected, int ch = 0)
{
    const double hz = 440.0 * std::exp2 ((expected - 69.0) / 12.0);
    const int lo = (int) (sr / (hz * 1.35)), hi = (int) (sr / (hz / 1.35));
    std::vector<double> r ((size_t) (hi + 2), 0.0);
    const int n = to - from - hi - 2;
    double top = -1.0;
    int best = lo;
    for (int lag = lo - 1; lag <= hi + 1; ++lag)
    {
        double s = 0.0, ea = 1e-20, eb = 1e-20;
        for (int i = 0; i < n; ++i)
        {
            const double x = b.getSample (ch, from + i), y = b.getSample (ch, from + i + lag);
            s += x * y; ea += x * x; eb += y * y;
        }
        r[(size_t) lag] = s / std::sqrt (ea * eb);
        if (lag >= lo && lag <= hi && r[(size_t) lag] > top) { top = r[(size_t) lag]; best = lag; }
    }
    const double a = r[(size_t) best - 1], m = r[(size_t) best], c = r[(size_t) best + 1];
    const double offset = 0.5 * (a - c) / (a - 2.0 * m + c);
    return 69.0 + 12.0 * std::log2 (sr / (best + offset) / 440.0);
}

/** Energy of a frequency range in dB. */
double bandDb (const juce::AudioBuffer<float>& b, int from, int to, double sr, double lo, double hi, int ch = 0)
{
    constexpr int order = 12, size = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> d ((size_t) size * 2);
    double sum = 1.0e-20;
    int frames = 0;
    for (int pos = from; pos + size <= to; pos += size / 2, ++frames)
    {
        std::fill (d.begin(), d.end(), 0.0f);
        for (int i = 0; i < size; ++i)
            d[(size_t) i] = b.getSample (ch, pos + i) * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / size));
        fft.performFrequencyOnlyForwardTransform (d.data());
        for (int k = juce::jmax (1, (int) (lo * size / sr)); k < juce::jmin (size / 2, (int) (hi * size / sr)); ++k) sum += (double) d[(size_t) k] * d[(size_t) k];
    }
    return 10.0 * std::log10 (sum / juce::jmax (1, frames));
}
} // namespace

//==============================================================================
static void testTransparency()
{
    std::cout << "Transparency and latency: Init passes the voice unchanged, in every routing\n";
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
    {
        const auto in = TestVoice::phrase (sr, { 57, 60, 64, 0, 62 }, 0.4, 0.0, 0.0, true);
        for (int mode = 0; mode < 2; ++mode)
            for (int monitoring = 0; monitoring < 2; ++monitoring)
            {
                auto p = makeProcessor (sr);
                setParam (*p, ids::inputMode, (float) mode);
                setParam (*p, ids::monitoring, (float) monitoring);
                const auto out = run (*p, in);
                const float n = nullDb (out, in, 0, in.getNumSamples());
                const double ms = 1000.0 * p->getLatencySamples() / sr;
                std::cout << "  " << sr << " Hz " << (mode ? "stereo " : "mono ") << (monitoring ? "mixing" : "tracking") << ": latency " << juce::String (ms, 2) << " ms, null " << juce::String (n, 1) << " dB\n";
                check (n < -100.0f, "Init is not transparent: " + juce::String (n, 1) + " dB");
                check (monitoring ? ms < 75.0 : ms < 3.5, "latency too long: " + juce::String (ms, 2));

                // bypass nulls with the same latency
                setParam (*p, ids::bypass, 1.0f);
                setParam (*p, ids::compOn, 1.0f);
                setParam (*p, ids::optoAmount, 80.0f);
                setParam (*p, ids::inputGain, 6.0f);
                p->prepareToPlay (sr, 512);
                check (nullDb (run (*p, in), in, (int) (sr * 0.1), in.getNumSamples()) < -100.0f, "bypass does not null");
            }
    }
}

static void testTune()
{
    std::cout << "Tune: detection, correction, transposition, formants\n";
    const double sr = 48000.0;
    // with nothing to correct the resynthesis must be (nearly) the original
    for (float note : { 43.0f, 50.0f, 57.0f, 64.0f, 71.0f, 78.0f })
    {
        const auto in = TestVoice::phrase (sr, { note, note }, 0.7);
        auto p = makeProcessor (sr);
        setParam (*p, ids::tuneOn, 1.0f);
        setParam (*p, ids::tuneSpeed, 0.0f);
        const auto out = run (*p, in);
        const float n = nullDb (out, in, (int) (0.15 * sr), (int) (0.6 * sr));
        std::cout << "  resynthesis at " << noteName ((int) note) << ": null " << juce::String (n, 1) << " dB\n";
        check (n < -30.0f, "resynthesis differs from the voice at note " + juce::String (note) + ": " + juce::String (n, 1) + " dB");
    }
    for (int monitoring : { 0, 1 })
        for (float note : { 43.0f, 50.0f, 57.0f, 64.0f, 71.0f, 78.0f })
            for (float cents : { -35.0f, 35.0f })
            {
                const auto in = TestVoice::phrase (sr, { note, note }, 0.7, cents);
                auto p = makeProcessor (sr);
                setParam (*p, ids::monitoring, (float) monitoring);
                setParam (*p, ids::tuneOn, 1.0f);
                setParam (*p, ids::tuneSpeed, 100.0f);
                const auto out = run (*p, in);
                const double got = noteOf (out, (int) (0.25 * sr), (int) (0.6 * sr), sr, note);
                check (std::abs (got - note) < 0.04, "tune " + juce::String (monitoring ? "mixing" : "tracking") + ": note " + juce::String (note) + " came out at " + juce::String (got, 3));
                if (monitoring == 1 || cents > 0) std::cout << "  " << (monitoring ? "mixing  " : "tracking") << " " << juce::String (note + cents / 100, 2) << " -> " << juce::String (got, 3) << "\n";
            }

    // out of the scale -> into it, and scale-step shifts
    {
        const auto in = TestVoice::phrase (sr, { 61, 61 }, 0.7, 20.0);        // C#4 sharp, in C major the nearest note is D
        auto p = makeProcessor (sr);
        setParam (*p, ids::tuneOn, 1.0f);
        setParam (*p, ids::tuneSpeed, 100.0f);
        setParam (*p, ids::scale, (float) (int) Scale::major);
        auto out = run (*p, in);
        double got = noteOf (out, (int) (0.25 * sr), (int) (0.6 * sr), sr, 62.0);
        check (std::abs (got - 62.0) < 0.05, "scale correction: " + juce::String (got, 2));
        setParam (*p, ids::tuneShift, 2.0f);                                  // two steps above D = F
        p->prepareToPlay (sr, 512);
        out = run (*p, in);
        got = noteOf (out, (int) (0.25 * sr), (int) (0.6 * sr), sr, 65.0);
        check (std::abs (got - 65.0) < 0.05, "shift by scale steps: " + juce::String (got, 2));
    }
    // reference pitch
    {
        const auto in = TestVoice::phrase (sr, { 69, 69 }, 0.7, -10.0);
        auto p = makeProcessor (sr);
        setParam (*p, ids::tuneOn, 1.0f);
        setParam (*p, ids::tuneSpeed, 100.0f);
        setParam (*p, ids::refPitch, 432.0f);
        const double got = noteOf (run (*p, in), (int) (0.25 * sr), (int) (0.6 * sr), sr, 69.0);
        check (std::abs (got - (69.0 + 12.0 * std::log2 (432.0 / 440.0))) < 0.04, "reference pitch: " + juce::String (got, 2));
    }
    // formant: the resonances move, the pitch stays
    {
        const auto in = TestVoice::phrase (sr, { 48, 48 }, 0.8);
        double centre[2] {};
        for (int i = 0; i < 2; ++i)
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::tuneOn, 1.0f);
            setParam (*p, ids::tuneSpeed, 0.0f);
            setParam (*p, ids::tuneFormant, i == 0 ? -4.0f : 4.0f);
            const auto out = run (*p, in);
            const double got = noteOf (out, (int) (0.25 * sr), (int) (0.7 * sr), sr, 48.0);
            check (std::abs (got - 48.0) < 0.04, "formant shift moved the pitch: " + juce::String (got, 2));
            double power = 0.0, weighted = 0.0;
            for (double f = 300.0; f < 5000.0; f *= 1.12) { const double e = std::pow (10.0, bandDb (out, (int) (0.2 * sr), (int) (0.7 * sr), sr, f, f * 1.12) * 0.05); power += e; weighted += e * std::log2 (f); }
            centre[i] = weighted / power;
        }
        std::cout << "  formant -4 / +4 st: spectral centre moves " << juce::String (12.0 * (centre[1] - centre[0]), 1) << " st\n";
        check (centre[1] - centre[0] > 0.25, "formant shift has no effect");
    }
    // a moving phrase, hard tuned and transposed: no clicks, no drop-outs
    for (int shift : { 0, 5, -5, 12 })
    {
        const auto in = TestVoice::phrase (sr, { 57, 59, 60, 64, 62, 57, 52, 55 }, 0.3, 25.0, 30.0);
        auto p = makeProcessor (sr);
        setParam (*p, ids::tuneOn, 1.0f);
        setParam (*p, ids::tuneSpeed, 90.0f);
        setParam (*p, ids::tuneShift, (float) shift);
        const auto out = run (*p, in);
        const int n = in.getNumSamples();
        const double air = bandDb (out, 2000, n, sr, 14000, 20000) - bandDb (out, 2000, n, sr, 200, 4000), was = bandDb (in, 2000, n, sr, 14000, 20000) - bandDb (in, 2000, n, sr, 200, 4000);
        float worst = 100.0f;
        for (int k = 0; k < 8; ++k)
            for (double t = 0.05; t < 0.2; t += 0.02)
                worst = juce::jmin (worst, rmsDb (out, (int) ((k * 0.3 + t) * sr), (int) ((k * 0.3 + t + 0.02) * sr)) - rmsDb (in, (int) ((k * 0.3 + t) * sr), (int) ((k * 0.3 + t + 0.02) * sr)));
        std::cout << "  phrase shifted " << shift << ": top octave " << juce::String (air - was, 1) << " dB, quietest moment " << juce::String (worst, 1) << " dB\n";
        check (air - was < 8.0, "clicks in the tuned phrase (" + juce::String (air - was, 1) + " dB)");
        check (worst > -8.0f, "drop-out in the tuned phrase (" + juce::String (worst, 1) + " dB)");
    }
    // humanize keeps vibrato on long notes, hard tune removes it
    {
        const auto in = TestVoice::phrase (sr, { 60, 60 }, 1.5, 15.0, 30.0);
        float depth[2] {}, mean[2] {};
        for (int i = 0; i < 2; ++i)
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::tuneOn, 1.0f);
            setParam (*p, ids::tuneSpeed, 100.0f);
            setParam (*p, ids::tuneHumanize, i == 0 ? 0.0f : 100.0f);
            const auto out = run (*p, in);
            float lo = 1e9f, hi = -1e9f, sum = 0.0f;
            int count = 0;
            for (double t = 0.8; t < 1.35; t += 0.01)
            {
                const double n = noteOf (out, (int) (t * sr), (int) ((t + 0.045) * sr), sr, 60.0);
                lo = juce::jmin (lo, (float) n); hi = juce::jmax (hi, (float) n); sum += (float) n; ++count;
            }
            depth[i] = (hi - lo) * 100.0f;
            mean[i] = sum / (float) count;
        }
        std::cout << "  vibrato of 60 ct: hard " << juce::String (depth[0], 1) << " ct, humanized " << juce::String (depth[1], 1) << " ct around " << juce::String (mean[1], 2) << "\n";
        check (depth[0] < 12.0f, "hard tune leaves vibrato");
        check (depth[1] > 35.0f, "humanize removes vibrato");
        check (std::abs (mean[1] - 60.0f) < 0.12f, "humanize misses the note");
    }
}

static void testHarmonies()
{
    std::cout << "Harmonies: intervals, MIDI, levels\n";
    const double sr = 48000.0;
    const auto in = TestVoice::phrase (sr, { 60, 60 }, 0.8);
    for (int monitoring : { 0, 1 })
        for (int tuneOn : { 0, 1 })
            for (auto [interval, octave, expected] : { std::tuple<int, int, double> { 2, 0, 64.0 }, { 4, 0, 67.0 }, { -5, 0, 52.0 }, { 0, -1, 48.0 }, { 7, 0, 72.0 } })
            {
                auto p = makeProcessor (sr);
                setParam (*p, ids::monitoring, (float) monitoring);
                setParam (*p, ids::tuneOn, (float) tuneOn);
                setParam (*p, ids::scale, (float) (int) Scale::major);
                setParam (*p, ids::mainMute, 1.0f);
                setParam (*p, ids::harmRndPitch, 0.0f);
                setParam (*p, ids::harmLowCut, 20.0f);
                setParam (*p, ids::voice (0, "on"), 1.0f);
                setParam (*p, ids::voice (0, "interval"), (float) interval);
                setParam (*p, ids::voice (0, "octave"), (float) octave);
                setParam (*p, ids::voice (0, "level"), 0.0f);
                const auto out = run (*p, in);
                const double got = noteOf (out, (int) (0.3 * sr), (int) (0.7 * sr), sr, expected);
                check (std::abs (got - expected) < 0.06, "harmony " + juce::String (interval) + "/" + juce::String (octave) + " sings " + juce::String (got, 2) + " instead of " + juce::String (expected));
                const float level = rmsDb (out, (int) (0.3 * sr), (int) (0.7 * sr)) - rmsDb (in, (int) (0.3 * sr), (int) (0.7 * sr));
                if (monitoring && tuneOn) std::cout << "  interval " << interval << " oct " << octave << " -> " << juce::String (got, 2) << ", " << juce::String (level, 1) << " dB\n";
                check (std::abs (level) < 5.0f, "harmony level off by " + juce::String (level, 1));
            }

    // MIDI: one note gets all voices, three notes share them 3 / 3 / 2; releasing silences
    {
        auto p = makeProcessor (sr);
        setParam (*p, ids::midiOn, 1.0f);
        setParam (*p, ids::mainMute, 1.0f);
        setParam (*p, ids::midiSpread, 0.0f);
        setParam (*p, ids::harmRndPitch, 0.0f);
        juce::MidiBuffer m;
        m.addEvent (juce::MidiMessage::noteOn (1, 65, (juce::uint8) 100), 100);
        auto out = run (*p, in, 512, m);
        const double got = noteOf (out, (int) (0.3 * sr), (int) (0.7 * sr), sr, 65.0);
        check (std::abs (got - 65.0) < 0.06, "MIDI harmony sings " + juce::String (got, 2));
        int count = 0;
        for (auto& n : p->getEngine().harmonizer.midiNote) count += n.load() == 65 ? 1 : 0;
        check (count == 8, "one MIDI note should get eight voices, got " + juce::String (count));

        juce::MidiBuffer more;
        more.addEvent (juce::MidiMessage::noteOn (1, 69, (juce::uint8) 100), 10);
        more.addEvent (juce::MidiMessage::noteOn (1, 72, (juce::uint8) 100), 20);
        run (*p, in, 512, more);
        int counts[3] {};
        for (auto& n : p->getEngine().harmonizer.midiNote) { const int v = n.load(); counts[0] += v == 65; counts[1] += v == 69; counts[2] += v == 72; }
        check (counts[0] == 3 && counts[1] == 3 && counts[2] == 2, "three notes share " + juce::String (counts[0]) + "/" + juce::String (counts[1]) + "/" + juce::String (counts[2]));

        juce::MidiBuffer off;
        for (int n : { 65, 69, 72 }) off.addEvent (juce::MidiMessage::noteOff (1, n), 0);
        out = run (*p, in, 512, off);
        check (rmsDb (out, (int) (0.4 * sr), (int) (0.7 * sr)) < -70.0f, "voices keep singing after note off");

        // Hold sustains, a new chord replaces
        setParam (*p, ids::midiHold, 1.0f);
        juce::MidiBuffer chord;
        chord.addEvent (juce::MidiMessage::noteOn (1, 67, (juce::uint8) 100), 0);
        chord.addEvent (juce::MidiMessage::noteOff (1, 67), 4000);
        out = run (*p, in, 512, chord);
        check (rmsDb (out, (int) (0.4 * sr), (int) (0.7 * sr)) > -50.0f, "Hold does not sustain");
        juce::MidiBuffer next;
        next.addEvent (juce::MidiMessage::noteOn (1, 64, (juce::uint8) 100), 0);
        run (*p, in, 512, next);
        bool only = true;
        for (auto& n : p->getEngine().harmonizer.midiNote) only = only && n.load() == 64;
        check (only, "a new chord does not replace the held one");

        // Unison: 4 voices per note, two notes at most, the oldest gives way
        setParam (*p, ids::midiHold, 0.0f);
        setParam (*p, ids::midiUnison, 1.0f);
        setParam (*p, ids::midiVoices, 1.0f);
        juce::MidiBuffer stack;
        for (int n : { 67, 71 }) stack.addEvent (juce::MidiMessage::noteOn (1, n, (juce::uint8) 100), 0);
        run (*p, in, 512, stack);
        int c67 = 0, c71 = 0, c64 = 0;
        for (auto& n : p->getEngine().harmonizer.midiNote) { const int v = n.load(); c64 += v == 64; c67 += v == 67; c71 += v == 71; }
        check (c64 == 0 && c67 == 4 && c71 == 4, "unison allocation " + juce::String (c64) + "/" + juce::String (c67) + "/" + juce::String (c71));
    }
}

static void testTracking()
{
    std::cout << "Pitch tracking on a phrase with consonants, vibrato and jumps\n";
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (int monitoring : { 0, 1 })
            for (int base : { 45, 57, 69 })
            {
                const std::vector<double> notes { (double) base, base + 4.0, base + 7.0, base + 12.0, base + 5.0, 0.0, base + 2.0, base - 3.0 };
                const double each = 0.35;
                const auto in = TestVoice::phrase (sr, notes, each, 0.0, 25.0, true);
                Tune tune;
                tune.prepare (sr, (int) (0.05 * sr));
                const int latency = (int) ((monitoring ? 0.034 : 0.010) * sr);
                tune.setLatency (latency, monitoring == 0);
                Tune::Params tp;
                tp.on = true;
                tp.retune = false;
                int voiced = 0, missed = 0, wrong = 0, falseVoice = 0, rest = 0;
                std::vector<float> x (64);
                for (int pos = 0; pos + 64 <= in.getNumSamples(); pos += 64)
                {
                    std::copy_n (in.getReadPointer (0, pos), 64, x.data());
                    float* const channels[] { x.data() };
                    tune.process (channels, 1, 64, tp, true);
                    const double t = (double) (pos + 64 - latency) / sr;
                    if (t < 0.0) continue;
                    const int k = (int) (t / each);
                    const double local = t - k * each;
                    const float got = tune.meterNote.load();
                    if (k >= (int) notes.size()) break;
                    if (notes[(size_t) k] <= 0.0) { if (local > 0.06) { ++rest; falseVoice += got > 0.0f; } continue; }
                    if (local < 0.14 || local > each - 0.06) continue;
                    ++voiced;
                    if (got <= 0.0f) ++missed;
                    else if (std::abs (got - notes[(size_t) k]) > 1.0) ++wrong;
                }
                const double bad = 100.0 * (missed + wrong) / juce::jmax (1, voiced);
                if (bad > 0.0 || falseVoice > 0) std::cout << "  " << sr << (monitoring ? " mixing " : " tracking ") << noteName (base) << ": missed " << missed << ", wrong " << wrong << " of " << voiced << ", voiced in rests " << falseVoice << "/" << rest << "\n";
                check (bad < 3.0, "pitch tracking errors " + juce::String (bad, 1) + " %");
                check (falseVoice <= rest / 10, "pitch found in silence");
            }
}

static void testOctaves()
{
    std::cout << "Pitch tracking of every note on three vowels\n";
    const double sr = 48000.0;
    for (int monitoring : { 0, 1 })
        for (int vowel = 0; vowel < 3; ++vowel)
        {
            juce::StringArray bad;
            int frames = 0, wrong = 0;
            for (int note = 40; note <= 81; ++note)
            {
                // a steady note with a slow swell of +-30 ct
                std::vector<double> notes ((size_t) vowel, 0.0);
                notes.push_back (note);
                const double each = 0.5;
                const auto in = TestVoice::phrase (sr, notes, each, 0.0, 30.0, false, note);
                Tune tune;
                tune.prepare (sr, (int) (0.05 * sr));
                const int latency = (int) ((monitoring ? 0.034 : 0.010) * sr);
                tune.setLatency (latency, monitoring == 0);
                Tune::Params tp;
                tp.on = true;
                tp.retune = false;
                int off = 0, all = 0;
                std::vector<float> x (64);
                for (int pos = 0; pos + 64 <= in.getNumSamples(); pos += 64)
                {
                    std::copy_n (in.getReadPointer (0, pos), 64, x.data());
                    float* const channels[] { x.data() };
                    tune.process (channels, 1, 64, tp, true);
                    const double local = (double) (pos + 64 - latency) / sr - vowel * each;
                    if (local < 0.06 || local > each - 0.06) continue;
                    const float got = tune.meterNote.load();
                    ++all;
                    off += std::abs (got - (float) note) > 1.0f;
                }
                frames += all;
                wrong += off;
                if (off * 20 > all) bad.add (noteName (note) + " " + juce::String (100 * off / all) + "%");
            }
            std::cout << (monitoring ? "  mixing   " : "  tracking ") << juce::StringArray { "ah", "ee", "oh" }[vowel] << ": " << wrong << " of " << frames << " wrong " << bad.joinIntoString (", ") << "\n";
            check (bad.isEmpty(), "notes read in the wrong octave: " + bad.joinIntoString (", "));
        }
}

static void testSinger()
{
    std::cout << "A singer who is hard to follow: legato, vibrato, creak, noise, runs\n";
    // at most: percent of the time without or on a wrong pitch, percent of marks that miss a pulse, percent of the time on another note than the one meant
    struct Limit { const char* name; double pitch, slips, off, pitchTracking, slipsTracking, offTracking; };
    static constexpr Limit limits[] { { "legato",  1.0, 0.1, 9.0,   2.0, 0.2, 12.0 }, { "vibrato", 0.5, 0.1, 5.0,   1.5, 0.2, 7.0 }, { "sloppy", 1.0, 0.1, 20.0,  1.5, 0.2, 24.0 },
                                      { "creak",   1.5, 0.2, 9.0,   2.5, 0.4, 12.0 }, { "breathy", 1.0, 0.1, 9.0,   2.0, 0.2, 12.0 }, { "rough",  1.0, 0.1, 6.0,   2.0, 0.3, 10.0 },
                                      { "room",    1.8, 0.1, 10.0,  3.5, 0.4, 14.0 }, { "runs",    4.0, 0.1, 17.0, 10.0, 0.3, 38.0 }, { "words",  1.0, 0.3, 5.0,   2.5, 0.3, 11.0 },
                                      { "trill",   2.0, 0.1, 15.0,  5.0, 0.3, 25.0 } };
    juce::StringArray names;
    for (auto& l : limits) names.add (l.name);
    for (bool mixing : { true, false })
    {
        const auto scores = pitchbench::averages (mixing, names);
        for (auto& l : limits)
        {
            const auto& s = scores.at (l.name);
            const double pitch = s.missed + s.wrong;
            const auto what = juce::String (l.name) + (mixing ? " mixing" : " tracking");
            std::cout << "  " << what.paddedRight (' ', 18) << "pitch wrong " << juce::String (pitch, 2) << " %, pulses missed " << juce::String (s.slips, 2) << " %, on another note " << juce::String (s.off, 1) << " %\n";
            check (pitch < (mixing ? l.pitch : l.pitchTracking), what + ": the pitch is wrong " + juce::String (pitch, 2) + " % of the time");
            check (s.slips < (mixing ? l.slips : l.slipsTracking), what + ": " + juce::String (s.slips, 2) + " % of the marks miss a pulse");
            if (juce::String (l.name) == "words") check (s.invented < 16.0, what + ": breath and room are taken for the voice " + juce::String (s.invented, 1) + " % of the time");
            check (s.off < (mixing ? l.off : l.offTracking), what + ": tuned to another note " + juce::String (s.off, 1) + " % of the time");
        }
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            const double weak = pitchbench::weakestStart (sr, mixing);
            check (weak < 1.0, "notes start " + juce::String (weak, 1) + " dB too quiet at " + juce::String (sr));
        }
        for (double base : { 43.0, 55.0, 67.0, 76.0 })
            for (auto& s : Singer::scenarios (base))
                if (s.name == "legato" || s.name == "scoops" || s.name == "runs")
                {
                    const double away = pitchbench::awayFromKey (s, 48000.0, mixing);
                    check (away < (s.name == "runs" ? 8.0 : 2.0), "a voice on a held key leaves it " + juce::String (away, 1) + " % of the time while the lead sings " + s.name);
                }
    }
}

/** What untrained singers do: every note somewhere else, held between two of them. */
static void testKey()
{
    int changes = 0;
    for (int seed = 1; seed <= 20; ++seed) changes += pitchbench::changesBetweenNotes (seed);
    std::cout << "A pitch held between two notes: the note changes " << juce::String (changes / 20.0, 1) << " times in ten seconds\n";
    check (changes < 20 * 8.5, "a trembling pitch between two notes makes the note jump");

    std::cout << "The key found from the voice\n";
    for (bool mixing : { true, false })
    {
        const auto s = pitchbench::keysFound (mixing, 3, 7);
        std::cout << "  " << (mixing ? "mixing:   " : "tracking: ") << s.songs << " songs, answered " << s.answered << " after " << juce::String (s.seconds, 1) << " s, right notes "
                  << s.sameNotes << ", right name " << s.exact << "; without a key " << s.keyless << ", answered " << s.keylessAnswered << "\n";
        check (s.answered >= s.songs * 9 / 10, "a clear key is not found");
        check (s.sameNotes >= s.answered * 9 / 10, "the wrong key is found");
        check (s.exact >= s.answered * 6 / 10, "the relative key is found too often");
        check (s.keylessAnswered <= 1, "a key is found where there is none");

        const auto u = pitchbench::keysFound (mixing, 2, 11, 0.8);
        std::cout << "    untrained: " << u.songs << " songs, answered " << u.answered << ", right notes " << u.sameNotes << "; without a key " << u.keyless << ", answered " << u.keylessAnswered << "\n";
        check (u.answered >= u.songs * 3 / 4, "an untrained singer gets no key");
        check (u.sameNotes >= u.answered * 8 / 10, "an untrained singer gets the wrong key");
        check (u.keylessAnswered <= 1, "a key is found where an untrained singer has none");
    }

    const auto play = [] (StVoxProcessor& p, const juce::AudioBuffer<float>& song, juce::AudioBuffer<float>* out = nullptr)
    {
        juce::MidiBuffer midi;
        juce::AudioBuffer<float> b (2, 512);
        for (int at = 0; at + 512 <= song.getNumSamples(); at += 512)
        {
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, song, c % song.getNumChannels(), at, 512);
            p.processBlock (b, midi);
            if (out != nullptr) for (int c = 0; c < 2; ++c) out->copyFrom (c, at, b, c, 0, 512);
        }
        p.storeDetectedKey();                            // a timer does this in the plug-in
    };
    const auto is = [] (StVoxProcessor& p, int root, Scale scale) { return juce::roundToInt (p.apvts.getRawParameterValue (ids::root)->load()) == root && p.getScale() == scale; };

    // D major, 30 cents flat, into a plug-in set to something else
    const auto song = TestVoice::phrase (48000.0, { 62, 64, 66, 69, 67, 66, 64, 62, 0, 66, 67, 69, 71, 69, 67, 66, 64, 0, 62, 61, 62, 66, 64, 62, 62, 0 }, 0.45, -30.0, 30.0, true);
    juce::AudioBuffer<float> twice (1, 3 * song.getNumSamples());
    for (int i = 0; i < 3; ++i) twice.copyFrom (0, i * song.getNumSamples(), song, 0, 0, song.getNumSamples());
    for (bool tracking : { false, true })
    {
        auto p = makeProcessor (48000.0);
        auto still = makeProcessor (48000.0);
        for (auto* q : { p.get(), still.get() })
        {
            setParam (*q, ids::root, 9.0f); setParam (*q, ids::scale, 2.0f); setParam (*q, ids::tuneOn, 1.0f);
            setParam (*q, ids::monitoring, tracking ? 0.0f : 1.0f);
            q->applyPendingChanges();
            q->apvts.copyState();                        // parameters reach the undo history on a timer: do it now
            q->undoManager.clearUndoHistory();
        }
        const auto before = p->getLatencySamples();
        juce::AudioBuffer<float> a (2, twice.getNumSamples()), b (2, twice.getNumSamples());
        a.clear(); b.clear();
        p->startKeyDetection();
        check (p->getKeyFinder().isListening(), "it does not listen");
        play (*p, twice, &a);
        play (*still, twice, &b);
        const auto key = p->getKeyFinder().getAnswers()[0];
        check (p->getKeyOutcome() == KeyFinder::Outcome::found && ! p->getKeyFinder().isListening(), "D major is not found");
        check (is (*p, 2, Scale::major), "D major is not set, but " + key.text());
        check (p->getLatencySamples() == before, "listening changes the latency");
        double most = 0.0;
        for (int c = 0; c < 2; ++c) for (int i = 0; i < a.getNumSamples(); ++i) most = juce::jmax (most, (double) std::abs (a.getSample (c, i) - b.getSample (c, i)));
        check (most == 0.0, "listening changes the sound");

        p->apvts.copyState();
        check (p->undoManager.getUndoDescription() == "Key: D Major", "the undo step is called \"" + p->undoManager.getUndoDescription() + "\"");
        p->undoManager.undo();
        check (is (*p, 9, Scale::naturalMinor), "one undo does not bring back the key");
        p->undoManager.redo();
        check (is (*p, 2, Scale::major), "redo does not set the key again");

        // another of the answers by hand
        const auto other = p->getKeyFinder().getAnswers()[1];
        p->applyKey (other);
        check (other.isValid() && is (*p, other.root, other.scale), "the second answer can't be chosen");
    }

    // nothing changes without a clear answer: one held note, a word too little, no audio at all, a wish to stop early
    const auto hum = TestVoice::phrase (48000.0, std::vector<double> (28, 62.0), 1.0, 0.0, 20.0);
    juce::AudioBuffer<float> word (1, 48000), nothing (1, 48000 * 30);
    word.copyFrom (0, 0, song, 0, 0, 48000);
    nothing.clear();
    for (const juce::AudioBuffer<float>* what : std::initializer_list<const juce::AudioBuffer<float>*> { &hum, &word, &nothing, nullptr })
    {
        auto p = makeProcessor (48000.0);
        setParam (*p, ids::root, 9.0f); setParam (*p, ids::scale, 2.0f);
        p->applyPendingChanges();
        p->startKeyDetection();
        if (what != nullptr) play (*p, *what);
        p->finishKeyDetection();
        p->storeDetectedKey();
        check (p->getKeyOutcome() == KeyFinder::Outcome::unclear && ! p->getKeyFinder().isListening(), "too little singing gives a key");
        check (is (*p, 9, Scale::naturalMinor), "an unclear key is set");
    }

    // stopped by hand once enough has been heard, with the host already silent; and it can begin again
    auto p = makeProcessor (48000.0);
    for (int round = 0; round < 2; ++round)
    {
        setParam (*p, ids::root, 9.0f); setParam (*p, ids::scale, 2.0f);
        p->startKeyDetection();
        juce::AudioBuffer<float> part (1, 48000 * 7);
        part.copyFrom (0, 0, song, 0, 0, part.getNumSamples());
        play (*p, part);
        check (p->getKeyFinder().isListening(), "it stops listening too early");
        p->finishKeyDetection();
        p->storeDetectedKey();
        check (is (*p, 2, Scale::major), "stopped by hand, D major is not set");
    }
}

static void testGate()
{
    std::cout << "Gate: opens, holds, closes\n";
    const double sr = 48000.0;
    juce::AudioBuffer<float> in (2, (int) sr * 2);
    for (int i = 0; i < in.getNumSamples(); ++i)
    {
        const double t = i / sr, level = t < 0.5 ? 0.003 : t < 1.0 ? 0.3 : 0.003;       // -50 dB, -10 dB, -50 dB
        for (int c = 0; c < 2; ++c) in.setSample (c, i, (float) (level * std::sin (juce::MathConstants<double>::twoPi * 440.0 * t)));
    }
    auto p = makeProcessor (sr);
    setParam (*p, ids::gateOpen, -30.0f);
    setParam (*p, ids::gateClose, -36.0f);
    setParam (*p, ids::gateHold, 100.0f);
    const auto out = run (*p, in);
    check (rmsDb (out, (int) (0.3 * sr), (int) (0.45 * sr)) < -90.0f, "gate stays open below its threshold");
    check (std::abs (rmsDb (out, (int) (0.6 * sr), (int) (0.9 * sr)) - rmsDb (in, (int) (0.6 * sr), (int) (0.9 * sr))) < 0.1f, "gate changes the open level");
    check (std::abs (rmsDb (out, (int) (1.05 * sr), (int) (1.1 * sr)) - rmsDb (in, (int) (1.05 * sr), (int) (1.1 * sr))) < 3.0f, "gate does not hold");
    check (rmsDb (out, (int) (1.8 * sr), (int) (1.95 * sr)) < -90.0f, "gate does not close");
}

static void testShape()
{
    std::cout << "Shape: learns a voice and brings it to the target\n";
    const double sr = 48000.0;
    std::vector<double> notes;
    for (int i = 0; i < 24; ++i) notes.push_back (52 + (i * 5) % 12);
    auto in = TestVoice::phrase (sr, notes, 0.4, 0.0, 20.0, true);
    // a dull, boomy recording
    for (int c = 0; c < 2; ++c)
    {
        st::dsp::Biquad low, high;
        low.prepare (1); high.prepare (1);
        low.setParameters (st::dsp::BiquadType::lowShelf, sr, 260.0, 0.7, 8.0);
        high.setParameters (st::dsp::BiquadType::highShelf, sr, 2500.0, 0.7, -9.0);
        for (int i = 0; i < in.getNumSamples(); ++i) in.setSample (c, i, 0.5f * high.processSample (0, low.processSample (0, in.getSample (c, i))));
    }
    auto p = makeProcessor (sr);
    auto& shape = p->getEngine().shape;
    p->startShapeAnalysis();
    run (*p, in);
    check (shape.hasMeasured() && ! shape.isAnalysing(), "the analysis does not finish (progress " + juce::String (shape.progress(), 2) + ")");
    const auto before = shape.measured();

    // measure the corrected voice: analyse again behind a second instance
    const auto out = run (*p, in);
    check (allFinite (out), "Shape output not finite");
    auto q = makeProcessor (sr);
    q->startShapeAnalysis();
    run (*q, out);
    const auto after = q->getEngine().shape.measured();
    auto distance = [] (const ShapeCurve& c)
    {
        const auto t = ShapeTargets::fitted (0, c);
        float sum = 0.0f;
        for (int b = 4; b < 22; ++b) sum += (c[(size_t) b] - t[(size_t) b]) * (c[(size_t) b] - t[(size_t) b]);
        return std::sqrt (sum / 18.0f);
    };
    std::cout << "  distance to the target: " << juce::String (distance (before), 1) << " dB before, " << juce::String (distance (after), 1) << " dB after\n";
    check (distance (after) < distance (before) * 0.6f, "Shape does not approach its target");
    const float change = rmsDb (out, 0, out.getNumSamples()) - rmsDb (in, 0, in.getNumSamples());
    check (std::abs (change) < 4.0f, "Shape changes the level by " + juce::String (change, 1) + " dB");

    // the profile is part of the session
    juce::MemoryBlock state;
    p->storeShapeAnalysis();
    p->getStateInformation (state);
    auto r = makeProcessor (sr);
    r->setStateInformation (state.getData(), (int) state.getSize());
    r->stateRestored();                          // the shell calls this from the message loop
    check (r->getEngine().shape.hasMeasured() && std::abs (r->getEngine().shape.measured()[8] - before[8]) < 0.02f, "the analysis is not saved with the session");
    r->presets.loadPreset (0);
    check (r->getEngine().shape.hasMeasured(), "loading a preset forgets the analysis");

    // the filters follow the curve they are asked for
    {
        Shape s;
        s.prepare (sr, 64);
        s.setSpectral (false);
        ShapeCurve flat;
        for (int b = 0; b < shapebands::count; ++b) flat[(size_t) b] = ShapeTargets::curve (0)[(size_t) b] + (b == 12 ? 8.0f : b > 16 ? -5.0f : 0.0f);
        s.setMeasured (flat);
        Shape::Params sp;
        const auto want = Shape::correction (flat, true, sp);
        float worst = 0.0f;
        for (int b = 2; b < 23; ++b)
        {
            std::vector<float> x (48000);
            for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.1 * std::sin (juce::MathConstants<double>::twoPi * shapebands::freq (b) * (double) i / sr));
            for (int pos = 0; pos + 64 <= 48000; pos += 64) { float* ch[1] { x.data() + pos }; s.process (ch, 1, 64, sp); }
            double e = 0.0;
            for (size_t i = 24000; i < 47000; ++i) e += (double) x[i] * x[i];
            const float got = (float) (10.0 * std::log10 (e / 23000.0 / 0.005));
            worst = juce::jmax (worst, std::abs (got - want[(size_t) b]));
        }
        std::cout << "  curve error of the filters: " << juce::String (worst, 2) << " dB\n";
        check (worst < 1.0f, "Shape filters miss their curve by " + juce::String (worst, 2) + " dB");
    }

    // tilt and dynamics
    {
        auto t = makeProcessor (sr);
        setParam (*t, ids::shapeTilt, 6.0f);
        const auto tilted = run (*t, in);
        const int a = (int) sr, b = (int) (4 * sr);
        const double hi = bandDb (tilted, a, b, sr, 6000, 12000) - bandDb (in, a, b, sr, 6000, 12000), lo = bandDb (tilted, a, b, sr, 100, 200) - bandDb (in, a, b, sr, 100, 200);
        check (hi - lo > 9.0 && hi > 2.5 && lo < -2.5, "tilt " + juce::String (lo, 1) + " / " + juce::String (hi, 1));

        auto d = makeProcessor (sr);
        setParam (*d, ids::shapeDynamic, 100.0f);
        auto ringing = in;
        for (int c = 0; c < 2; ++c)
        {
            st::dsp::Biquad f;
            f.prepare (1);
            f.setParameters (st::dsp::BiquadType::peak, sr, 3200.0, 8.0, 15.0);       // a whistling resonance
            for (int i = 0; i < ringing.getNumSamples(); ++i) ringing.setSample (c, i, f.processSample (0, ringing.getSample (c, i)));
        }
        const auto tamed = run (*d, ringing);
        const double res = (bandDb (tamed, a, b, sr, 3000, 3400) - bandDb (tamed, a, b, sr, 400, 1000)) - (bandDb (ringing, a, b, sr, 3000, 3400) - bandDb (ringing, a, b, sr, 400, 1000));
        std::cout << "  Dynamics takes " << juce::String (-res, 1) << " dB off a resonance\n";
        check (res < -3.0, "Dynamics does not tame a resonance");
        check (std::abs (rmsDb (tamed, a, b) - rmsDb (ringing, a, b)) < 4.0f, "Dynamics changes the level by " + juce::String (rmsDb (tamed, a, b) - rmsDb (ringing, a, b), 1));
    }
}

static void testDeEsser()
{
    std::cout << "De-esser: turns sibilance down, leaves vowels alone, at any level\n";
    const double sr = 48000.0;
    const auto loud = TestVoice::phrase (sr, { 57, 60, 62, 64 }, 0.5, 0.0, 0.0, true);
    for (float gain : { 1.0f, 0.12f })
        for (int intensity = 0; intensity < 3; ++intensity)
        {
            auto in = loud;
            in.applyGain (gain);
            auto p = makeProcessor (sr);
            setParam (*p, ids::essAmount, 60.0f);
            setParam (*p, ids::essIntensity, (float) intensity);
            const auto out = run (*p, in);
            const int e0 = (int) (1.0 * sr), e1 = (int) (1.087 * sr), v0 = (int) (1.2 * sr), v1 = (int) (1.4 * sr);
            const float ess = (float) (bandDb (out, e0, e1, sr, 5500, 10000) - bandDb (in, e0, e1, sr, 5500, 10000)), vowel = rmsDb (out, v0, v1) - rmsDb (in, v0, v1);
            std::cout << "  " << (gain < 1 ? "quiet " : "loud  ") << (intensity == 0 ? "soft  " : intensity == 1 ? "medium" : "hard  ") << ": s " << juce::String (ess, 1) << " dB, vowel " << juce::String (vowel, 2) << " dB\n";
            check (ess < (intensity == 0 ? -2.0f : -4.5f), "sibilance only changes by " + juce::String (ess, 1));
            check (std::abs (vowel) < 0.4f, "the vowel changes by " + juce::String (vowel, 2));
        }
}

static void testEq()
{
    std::cout << "EQ: matches its drawn curve\n";
    const double sr = 48000.0;
    auto p = makeProcessor (sr);
    setParam (*p, ids::eq (0, "on"), 1.0f);  setParam (*p, ids::eq (0, "freq"), 120.0f); setParam (*p, ids::eq (0, "slope"), 2.0f);
    setParam (*p, ids::eq (1, "gain"), 4.0f);
    setParam (*p, ids::eq (3, "gain"), -8.0f);
    setParam (*p, ids::eq (5, "gain"), 5.0f);
    setParam (*p, ids::eq (6, "gain"), 6.0f);
    setParam (*p, ids::eqScale, 80.0f);
    const auto settings = p->readSettings().eq;
    float worst = 0.0f;
    for (double hz : { 60.0, 110.0, 250.0, 900.0, 2000.0, 5500.0, 9000.0, 14000.0 })
    {
        juce::AudioBuffer<float> in (2, 48000);
        for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) in.setSample (c, i, (float) (0.05 * std::sin (juce::MathConstants<double>::twoPi * hz * i / sr)));
        const auto out = run (*p, in);
        const float got = rmsDb (out, 20000, 44000) - rmsDb (in, 20000, 44000);
        double want = 0.0;
        for (int b = 0; b < eqband::count; ++b) want += VocalEq::magnitudeDb (b, settings.bands[(size_t) b], settings.scale, hz);
        worst = juce::jmax (worst, std::abs (got - (float) want));
    }
    check (worst < 0.6f, "EQ is off its curve by " + juce::String (worst, 2) + " dB");
}

static void testCompressor()
{
    std::cout << "Compressor: evens out, keeps the loudness\n";
    const double sr = 48000.0;
    // the same phrase, soft and loud lines alternating (20 dB apart)
    auto in = TestVoice::phrase (sr, { 57, 60, 62, 64, 57, 60, 62, 64 }, 0.5);
    for (int i = 0; i < in.getNumSamples(); ++i) if ((i / 48000) % 2 == 1) for (int c = 0; c < 2; ++c) in.setSample (c, i, in.getSample (c, i) * 0.15f);
    auto range = [&] (const juce::AudioBuffer<float>& b) { return rmsDb (b, (int) (2.2 * sr), (int) (2.9 * sr)) - rmsDb (b, (int) (3.2 * sr), (int) (3.9 * sr)); };
    for (int type = 0; type < 3; ++type)
        for (int variant = 0; variant < (type == 0 ? 2 : 3); ++variant)
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::compType, (float) type);
            setParam (*p, compAmountId ((CompType) type), 60.0f);
            setParam (*p, type == 0 ? ids::optoMode : type == 1 ? ids::fetRatio : ids::multiPreset, (float) variant);
            const auto out = run (*p, in);
            const float loud = rmsDb (out, 0, out.getNumSamples()) - rmsDb (in, 0, in.getNumSamples());
            std::cout << "  type " << type << "/" << variant << ": range " << juce::String (range (in), 1) << " -> " << juce::String (range (out), 1) << " dB, level " << juce::String (loud, 1) << " dB, GR " << juce::String (p->getEngine().comp.meterReductionDb.load(), 1) << "\n";
            check (range (out) < range (in) - 3.0f, "compressor " + juce::String (type) + " does not compress");
            check (std::abs (loud) < 5.0f, "compressor " + juce::String (type) + " changes the level by " + juce::String (loud, 1));
            check (allFinite (out), "compressor output");
        }
    // the tube stage adds harmonics
    auto p = makeProcessor (sr);
    setParam (*p, ids::compTube, 100.0f);
    juce::AudioBuffer<float> sine (2, 48000);
    for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) sine.setSample (c, i, (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 500.0 * i / sr)));
    const auto out = run (*p, sine);
    check (bandDb (out, 10000, 44000, sr, 900, 1100) > bandDb (out, 10000, 44000, sr, 400, 600) - 45.0, "the tube stage adds no second harmonic");
}

/** What goes deeper than one Compression control: Mix, detector low cut, attack and release. */
static void testCompressorDetails()
{
    std::cout << "Compressor: Mix, detector low cut, attack and release\n";
    const double sr = 48000.0;
    static const juce::String amounts[] = { ids::optoAmount, ids::fetAmount, ids::multiAmount };
    const auto voice = TestVoice::phrase (sr, { 57, 60, 64, 62 }, 0.5, 0.0, 0.0, true);
    for (int type = 0; type < 3; ++type)
    {
        auto p = makeProcessor (sr);
        setParam (*p, ids::compOn, 1.0f);
        setParam (*p, ids::compType, (float) type);
        setParam (*p, amounts[type], 80.0f);
        setParam (*p, ids::compMix, 0.0f);
        const auto dry = run (*p, voice);
        if (type < 2) check (nullDb (dry, voice, 5000, 90000) < -90.0f, "compressor " + juce::String (type) + " at 0 % Mix: " + juce::String (nullDb (dry, voice, 5000, 90000), 1) + " dB");
        else check (std::abs (rmsDb (dry, 5000, 90000) - rmsDb (voice, 5000, 90000)) < 0.1f, "Multi at 0 % Mix changes the level");
        auto reduction = [&] (float attack, float release, float cut)
        {
            auto q = makeProcessor (sr);
            setParam (*q, ids::compOn, 1.0f);
            setParam (*q, ids::compType, (float) type);
            setParam (*q, amounts[type], 70.0f);
            setParam (*q, ids::compAttack, attack);
            setParam (*q, ids::compRelease, release);
            setParam (*q, ids::compListenCut, cut);
            juce::AudioBuffer<float> in (2, 48000);       // a low tone
            for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) in.setSample (c, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 90.0 * i / sr)));
            run (*q, in);
            return q->getEngine().comp.meterReductionDb.load();
        };
        if (type < 2) check (std::abs (reduction (50, 50, 20)) > std::abs (reduction (50, 50, 500)) + 3.0f, "the detector's low cut does nothing in type " + juce::String (type));
        auto hold = [&] (float release)       // how much a loud syllable still pushes down 150 ms later
        {
            auto q = makeProcessor (sr);
            setParam (*q, ids::compOn, 1.0f);
            setParam (*q, ids::compType, (float) type);
            setParam (*q, amounts[type], 70.0f);
            setParam (*q, ids::compRelease, release);
            juce::AudioBuffer<float> in (2, 48000);
            for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) in.setSample (c, i, (float) ((i < 24000 ? 0.7 : 0.05) * std::sin (juce::MathConstants<double>::twoPi * 500.0 * i / sr)));
            const auto out = run (*q, in);
            return rmsDb (out, 24000 + 2400, 24000 + 7200) - rmsDb (out, 44000, 48000);
        };
        const float quick = hold (0), slow = hold (100);
        std::cout << "  type " << type << ": 100 ms after a loud syllable " << juce::String (quick, 1) << " dB (fast release) / " << juce::String (slow, 1) << " dB (slow)\n";
        check (slow < quick - 0.5f, "release does nothing in type " + juce::String (type));
    }
}

/** The modules behind Tune in any order: same latency, same silence in between, no clicks when it changes, undo and state. */
static void testOrder()
{
    std::cout << "Module order\n";
    for (int i = 0; i < ModuleOrder::variants; ++i)
    {
        const auto o = ModuleOrder::fromNumber (i);
        int seen = 0;
        for (auto m : o.modules) seen |= 1 << (int) m;
        check (seen == 0x7e && o.toNumber() == i, "order " + juce::String (i) + " does not survive the way there and back");
    }
    ModuleOrder o;
    o.move (ModuleId::saturation, 0);
    check (o.toText() == "Saturation, Gate, Shape, De-Esser, EQ, Compressor" && o.placeOf (ModuleId::eq) == 4, "moving a module: " + o.toText());

    const double sr = 48000.0;
    const auto in = TestVoice::phrase (sr, { 57, 60, 64, 62 }, 0.5, 0.0, 0.0, true);
    auto p = makeProcessor (sr);
    const int latency = p->getLatencySamples();
    p->setModuleOrder (o);
    auto out = run (*p, in);
    check (p->getLatencySamples() == latency, "the order changes the latency");
    check (nullDb (out, in, 0, in.getNumSamples()) < -100.0f, "a new order is not transparent");

    // the order matters: a compressor in front of a big EQ boost, and behind it
    float levels[2];
    for (int i = 0; i < 2; ++i)
    {
        auto q = makeProcessor (sr);
        setParam (*q, ids::compOn, 1.0f);
        setParam (*q, ids::fetAmount, 70.0f);
        setParam (*q, ids::compType, 1.0f);
        setParam (*q, ids::eq (3, "gain"), 12.0f);
        ModuleOrder order;
        if (i == 1) order.move (ModuleId::compressor, 0);
        q->setModuleOrder (order);
        q->prepareToPlay (sr, 512);
        levels[i] = rmsDb (run (*q, in), 0, in.getNumSamples());
    }
    check (std::abs (levels[0] - levels[1]) > 0.5f, "the order makes no difference");

    // changed while a voice is running: a short gap, no click
    juce::AudioBuffer<float> sine (2, 48000);
    for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) sine.setSample (c, i, (float) (0.4 * std::sin (juce::MathConstants<double>::twoPi * 220.0 * i / sr)));
    auto q = makeProcessor (sr);
    for (auto& id : { ids::gateOn, ids::shapeOn, ids::essOn, ids::compOn, ids::satOn }) setParam (*q, id, 1.0f);
    setParam (*q, ids::satMix, 40.0f);
    setParam (*q, ids::optoAmount, 50.0f);
    q->applyPendingChanges();
    float step = 0.0f, last = 0.0f;
    int quiet = 0;
    juce::MidiBuffer none;
    for (int pos = 0; pos + 480 <= 48000; pos += 480)
    {
        if (pos == 24000) q->setModuleOrder (o);
        juce::AudioBuffer<float> b (2, 480);
        for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, sine, c, pos, 480);
        q->processBlock (b, none);
        for (int i = 0; i < 480; ++i)
        {
            const float v = b.getSample (0, i);
            if (pos > 12000) step = juce::jmax (step, std::abs (v - last));
            if (pos > 24000 && std::abs (v) < 1.0e-4f && std::abs (last) < 1.0e-4f) ++quiet;
            last = v;
        }
    }
    std::cout << "  changed while playing: largest step " << juce::String (step, 4) << ", silent for " << juce::String (1000.0 * quiet / sr, 1) << " ms\n";
    check (step < 0.06f, "changing the order clicks (" + juce::String (step, 3) + ")");
    check (quiet < (int) (0.06 * sr), "changing the order leaves a long gap");

    q->apvts.copyState();          // the parameter reaches the undo history
    q->undoManager.undo();
    check (q->getModuleOrder().toNumber() == 0, "the order does not undo");
    q->setModuleOrder (o);
    juce::MemoryBlock state;
    q->getStateInformation (state);
    auto r = makeProcessor (sr);
    r->setStateInformation (state.getData(), (int) state.getSize());
    check (r->getModuleOrder().toNumber() == o.toNumber(), "the order is not part of the state");
    r->presets.loadPreset (0);
    check (r->getModuleOrder().toNumber() == 0, "Init keeps the order of the last preset");
}

/** Tune, harmonies and doubler on a stereo voice. */
static void testStereo()
{
    std::cout << "Stereo voices: tuned as one, the image stays, harmonies and doubler sing\n";
    const double sr = 48000.0;
    const auto mono = TestVoice::phrase (sr, { 57, 60, 64, 62 }, 0.5, 30.0);
    const int n = mono.getNumSamples();
    juce::AudioBuffer<float> in (2, n);          // off to the left, the right a little later
    for (int i = 0; i < n; ++i) { in.setSample (0, i, mono.getSample (0, i)); in.setSample (1, i, 0.5f * mono.getSample (0, juce::jmax (0, i - 9))); }
    for (int monitoring : { 0, 1 })
    {
        auto p = makeProcessor (sr);
        setParam (*p, ids::inputMode, 1.0f);
        setParam (*p, ids::monitoring, (float) monitoring);
        setParam (*p, ids::tuneOn, 1.0f);
        setParam (*p, ids::tuneSpeed, 100.0f);
        const auto out = run (*p, in);
        for (int c = 0; c < 2; ++c)
        {
            const double got = noteOf (out, (int) (0.2 * sr), (int) (0.45 * sr), sr, 57.0, c);
            check (std::abs (got - 57.0) < 0.04, "stereo tune, channel " + juce::String (c) + ": " + juce::String (got, 3));
        }
        const float image = rmsDb (out, 0, n, 0) - rmsDb (out, 0, n, 1), was = rmsDb (in, 0, n, 0) - rmsDb (in, 0, n, 1);
        std::cout << "  " << (monitoring ? "mixing  " : "tracking") << ": latency " << juce::String (1000.0 * p->getLatencySamples() / sr, 1) << " ms, sides " << juce::String (was, 2) << " -> " << juce::String (image, 2) << " dB\n";
        check (std::abs (image - was) < 0.3f, "stereo tune moves the image");
    }
    auto p = makeProcessor (sr);
    setParam (*p, ids::inputMode, 1.0f);
    p->applyVoicing (0);
    const auto out = run (*p, in);
    check (nullDb (out, in, 10000, 90000) > -20.0f && allFinite (out), "no harmonies in stereo");
}

static void testSaturation()
{
    std::cout << "Saturation: harmonics at a steady loudness, clean below the low cut, no aliasing\n";
    const double sr = 48000.0;
    const auto in = TestVoice::phrase (sr, { 57, 60, 62, 64 }, 0.5);
    for (int type = 0; type < 3; ++type)
        for (float drive : { 0.0f, 50.0f, 100.0f })
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::satType, (float) type);
            setParam (*p, ids::satMix, 100.0f);
            setParam (*p, ids::satDrive, drive);
            const auto out = run (*p, in);
            const float level = rmsDb (out, 0, out.getNumSamples()) - rmsDb (in, 0, in.getNumSamples());
            const double air = bandDb (out, 5000, 90000, sr, 6000, 14000) - bandDb (in, 5000, 90000, sr, 6000, 14000);
            std::cout << "  type " << type << " drive " << drive << ": level " << juce::String (level, 1) << " dB, highs " << juce::String (air, 1) << " dB\n";
            check (std::abs (level) < 3.0f, "saturation " + juce::String (type) + " changes the loudness by " + juce::String (level, 1));
            if (drive > 60.0f) check (air > 3.0, "saturation adds nothing");
            check (allFinite (out), "saturation output");
        }
    // aliasing: a 7 kHz sine through the hardest setting
    juce::AudioBuffer<float> sine (2, 48000);
    for (int i = 0; i < 48000; ++i) for (int c = 0; c < 2; ++c) sine.setSample (c, i, (float) (0.5 * std::sin (juce::MathConstants<double>::twoPi * 7000.0 * i / sr)));
    auto p = makeProcessor (sr);
    setParam (*p, ids::satType, 2.0f); setParam (*p, ids::satMix, 100.0f); setParam (*p, ids::satDrive, 60.0f);
    const auto out = run (*p, sine);
    const double alias = bandDb (out, 10000, 44000, sr, 100, 6000) - bandDb (out, 10000, 44000, sr, 6800, 7200);
    std::cout << "  aliases " << juce::String (alias, 1) << " dB\n";
    check (alias < -38.0, "aliasing " + juce::String (alias, 1) + " dB");
}

static void testEffects()
{
    std::cout << "Effects: echoes on time, tails, ducking, doubler\n";
    const double sr = 48000.0;
    juce::AudioBuffer<float> click (2, (int) (3 * sr));
    click.clear();
    for (int i = 0; i < 200; ++i) for (int c = 0; c < 2; ++c) click.setSample (c, 4800 + i, (float) (0.5 * std::sin (i * 0.4) * (1.0 - i / 200.0)));
    for (int type = 0; type < 4; ++type)
    {
        auto p = makeProcessor (sr);
        setParam (*p, ids::delayOn, 1.0f);
        setParam (*p, ids::delayType, (float) type);
        setParam (*p, ids::delaySync, 0.0f);
        setParam (*p, ids::delaySyncR, 0.0f);
        setParam (*p, ids::delayTime, 400.0f);
        setParam (*p, ids::delayTimeR, 250.0f);
        setParam (*p, ids::delayTaps, 1.0f);
        setParam (*p, ids::delayDiffusion, 0.0f);
        setParam (*p, ids::delayWidth, 0.0f);
        setParam (*p, ids::delayMod, 0.0f);
        setParam (*p, ids::delayMain, 100.0f);
        const auto out = run (*p, click);
        auto onset = [&] (int ch)
        {
            for (int i = 4800 + 2000; i < out.getNumSamples(); ++i) if (std::abs (out.getSample (ch, i)) > 0.02f) return 1000.0 * (i - 4800) / sr;
            return 0.0;
        };
        check (std::abs (onset (0) - 400.0) < 3.0, "delay type " + juce::String (type) + " answers after " + juce::String (onset (0), 1) + " ms");
        if (type == 3) check (std::abs (onset (1) - 250.0) < 3.0, "dual delay right after " + juce::String (onset (1), 1) + " ms");
        check (allFinite (out) && peakDb (out, 20000) < 0.0f, "delay output");
    }
    // runaway feedback stays bounded
    {
        auto p = makeProcessor (sr);
        setParam (*p, ids::delayOn, 1.0f);
        setParam (*p, ids::delayFeedback, 100.0f);
        setParam (*p, ids::delayDrive, 100.0f);
        setParam (*p, ids::delaySync, 0.0f);
        setParam (*p, ids::delayTime, 60.0f);
        setParam (*p, ids::delayMain, 100.0f);
        const auto voice = TestVoice::phrase (sr, { 57, 60, 64, 62, 57, 60, 64, 62 }, 0.5);
        const auto out = run (*p, voice);
        check (allFinite (out) && peakDb (out) < 0.1f, "full feedback runs away: " + juce::String (peakDb (out), 1));
    }
    for (int type = 0; type < 3; ++type)
    {
        auto p = makeProcessor (sr);
        setParam (*p, ids::reverbOn, 1.0f);
        setParam (*p, ids::reverbType, (float) type);
        setParam (*p, ids::reverbDecay, 1.5f);
        setParam (*p, ids::reverbMain, 100.0f);
        const auto out = run (*p, click);
        const float early = rmsDb (out, 12000, 16000), late = rmsDb (out, (int) (1.6 * sr), (int) (1.7 * sr));
        std::cout << "  reverb " << type << ": " << juce::String (early, 1) << " dB, 1.4 s later " << juce::String (late - early, 1) << " dB\n";
        check (early > -75.0f && late < early - 25.0f, "reverb " + juce::String (type) + " decay");
    }
    // ducking: the wet level drops under the voice
    {
        const auto voice = TestVoice::phrase (sr, { 57, 57, 57, 57 }, 0.5);
        double wet[2] {};
        for (int duck = 0; duck < 2; ++duck)
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::reverbOn, 1.0f);
            setParam (*p, ids::reverbMain, 100.0f);
            setParam (*p, ids::reverbDuck, duck == 1 ? 100.0f : 0.0f);
            auto out = run (*p, voice);
            for (int c = 0; c < 2; ++c) out.addFrom (c, 0, voice, c, 0, voice.getNumSamples(), -1.0f);
            wet[duck] = rmsDb (out, 30000, 60000);
        }
        check (wet[1] < wet[0] - 8.0, "ducking only changes the reverb by " + juce::String (wet[1] - wet[0], 1) + " dB");
    }
    // the delay into the reverb: its echoes get a tail, the voice itself stays dry
    {
        float tail[2];
        for (int i = 0; i < 2; ++i)
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::delayOn, 1.0f);
            setParam (*p, ids::delaySync, 0.0f);
            setParam (*p, ids::delayTime, 500.0f);
            setParam (*p, ids::delayFeedback, 0.0f);
            setParam (*p, ids::delayMain, 50.0f);
            setParam (*p, ids::reverbOn, 1.0f);
            setParam (*p, ids::reverbMain, 0.0f);
            setParam (*p, ids::reverbHarm, 0.0f);
            setParam (*p, ids::delayToReverb, i == 0 ? 0.0f : 100.0f);
            const auto out = run (*p, click);
            check (rmsDb (out, 4800 + 6000, 4800 + 20000) < -90.0f, "the dry voice reaches the reverb");
            tail[i] = rmsDb (out, 4800 + 24000 + 4800, 4800 + 24000 + 14400);
        }
        std::cout << "  delay into reverb: tail " << juce::String (tail[0], 1) << " -> " << juce::String (tail[1], 1) << " dB\n";
        check (tail[1] > tail[0] + 20.0f && tail[1] > -75.0f, "delay into reverb");
    }
    // modulation types and doubler: audible, wide, bounded
    const auto voice = TestVoice::phrase (sr, { 57, 60, 64, 62 }, 0.5);
    for (int type = 0; type < 4; ++type)
    {
        auto p = makeProcessor (sr);
        if (type < 3) { setParam (*p, ids::modOn, 1.0f); setParam (*p, ids::modType, (float) type); setParam (*p, ids::modMain, 70.0f); }
        else { setParam (*p, ids::doublerOn, 1.0f); setParam (*p, ids::doublerLevel, -6.0f); setParam (*p, ids::doublerSpread, 100.0f); }
        const auto out = run (*p, voice);
        double side = 0.0, mid = 1.0e-20;
        for (int i = 10000; i < out.getNumSamples(); ++i) { const double m = out.getSample (0, i) + out.getSample (1, i), s = out.getSample (0, i) - out.getSample (1, i); side += s * s; mid += m * m; }
        const double width = 10.0 * std::log10 (side / mid + 1e-20);
        check (allFinite (out) && width > -35.0, "effect " + juce::String (type) + " is not wide (" + juce::String (width, 1) + " dB)");
        check (nullDb (out, voice, 10000, 90000) > -30.0f, "effect " + juce::String (type) + " does nothing");
    }
}

/** The doubler: two more takes that stay in tune on average, hold up in mono and do not comb like a chorus. */
static void testDoubler()
{
    std::cout << "Doubler: pitch, mono sum, level\n";
    const double sr = 48000.0;
    const auto in = TestVoice::phrase (sr, { 57, 57, 57, 60, 60, 60, 64, 64 }, 0.6);
    const int n = in.getNumSamples();
    for (int mode = 0; mode < 2; ++mode)
        for (int monitoring = 0; monitoring < 2; ++monitoring)
        {
            auto p = makeProcessor (sr);
            setParam (*p, ids::inputMode, (float) mode);
            setParam (*p, ids::monitoring, (float) monitoring);
            setParam (*p, ids::doublerOn, 1.0f);
            setParam (*p, ids::doublerLevel, 0.0f);
            setParam (*p, ids::doublerSpread, 100.0f);
            auto wet = run (*p, in);
            const auto sum = wet;
            for (int c = 0; c < 2; ++c) wet.addFrom (c, 0, in, c, 0, n, -1.0f);
            // both takes on their own: near the lead's note, about as loud as the lead
            for (int c = 0; c < 2; ++c)
            {
                const double got = noteOf (wet, (int) (0.8 * sr), (int) (1.1 * sr), sr, 57.0, c);
                check (std::abs (got - 57.0) < 0.2, "take " + juce::String (c) + " sings " + juce::String (got, 2));
                const float level = rmsDb (wet, 0, n, c) - rmsDb (in, 0, n, c);
                check (std::abs (level) < 2.5f, "take " + juce::String (c) + " is " + juce::String (level, 1) + " dB off");
            }
            double across = 0.0, l = 1e-20, r = 1e-20, together = 0.0, alone = 1e-20;
            for (int i = 4800; i < n; ++i)
            {
                across += (double) wet.getSample (0, i) * wet.getSample (1, i); l += std::pow ((double) wet.getSample (0, i), 2); r += std::pow ((double) wet.getSample (1, i), 2);
                together += std::pow (0.5 * (sum.getSample (0, i) + sum.getSample (1, i)), 2); alone += std::pow ((double) in.getSample (0, i), 2);
            }
            const double same = across / std::sqrt (l * r), monoSum = 10.0 * std::log10 (together / alone);
            std::cout << "  " << (mode ? "stereo " : "mono ") << (monitoring ? "mixing  " : "tracking") << ": takes correlate " << juce::String (same, 2) << ", mono sum " << juce::String (monoSum, 1) << " dB over the lead\n";
            check (same < 0.9, "both takes are the same");
            check (monoSum > -0.5 && monoSum < 5.0, "the mono sum collapses");
        }
}

static void testLimiter()
{
    std::cout << "Limiter: never above its ceiling\n";
    const double sr = 48000.0;
    auto in = TestVoice::phrase (sr, { 45, 57, 64, 72 }, 0.5, 0.0, 20.0, true);
    in.applyGain (3.0f);
    for (float ceiling : { 0.0f, -3.0f, -12.0f })
        for (int block : { 64, 333 })
        {
            auto p = makeProcessor (sr, block);
            setParam (*p, ids::limiter, ceiling);
            setParam (*p, ids::inputGain, 12.0f);
            const auto out = run (*p, in, block);
            check (peakDb (out) <= ceiling + 0.01f, "limiter lets " + juce::String (peakDb (out), 2) + " dB through at " + juce::String (ceiling));
            check (rmsDb (out, 0, out.getNumSamples()) > ceiling - 20.0f, "limiter output too quiet");
        }
}

/** Every parameter at random values, odd block sizes, several rates and layouts: finite, bounded output. */
static void testStress()
{
    std::cout << "Stress: random settings, block sizes, rates, layouts\n";
    juce::Random rng (99);
    for (auto [sr, ins, outs] : { std::tuple<double, int, int> { 44100.0, 1, 1 }, { 48000.0, 1, 2 }, { 48000.0, 2, 2 }, { 96000.0, 2, 2 }, { 192000.0, 2, 2 }, { 22050.0, 2, 2 } })
    {
        auto p = std::make_unique<StVoxProcessor>();
        p->setPlayConfigDetails (ins, outs, sr, 512);
        p->prepareToPlay (sr, 512);
        const auto voice = TestVoice::phrase (sr, { 48, 55, 60, 0, 67, 72, 50, 62 }, 0.25, 12.0, 20.0, true);
        int pos = 0, limiterSince = -2;
        for (int round = 0; round < 60; ++round)
        {
            for (auto* prm : p->getParameters())
                if (rng.nextFloat() < 0.35f && prm != &p->param (ids::bypass)) prm->setValueNotifyingHost (rng.nextFloat());
            if (round % 3 == 0) p->applyPendingChanges();
            if (! isOn (*p, ids::limiterOn)) limiterSince = round;
            for (int block : { 1, 7, 63, 64, 65, 333, 2048 })
            {
                juce::AudioBuffer<float> buf (juce::jmax (ins, outs), block);
                for (int i = 0; i < block; ++i, pos = (pos + 1) % voice.getNumSamples())
                    for (int c = 0; c < buf.getNumChannels(); ++c) buf.setSample (c, i, c < ins ? voice.getSample (0, pos) : 0.0f);
                juce::MidiBuffer midi;
                if (rng.nextFloat() < 0.4f) midi.addEvent (rng.nextBool() ? juce::MidiMessage::noteOn (1, 40 + rng.nextInt (50), (juce::uint8) 90) : juce::MidiMessage::noteOff (1, 40 + rng.nextInt (50)), rng.nextInt (block));
                p->processBlock (buf, midi);
                bool ok = allFinite (buf);
                // + 24 dB of output gain behind the limiter; without it + 24 dB of input gain and every effect add up
                const float most = isOn (*p, ids::limiterOn) && round > limiterSince + 1 ? 16.5f : 120.0f;
                for (int c = 0; c < outs; ++c) ok = ok && buf.getMagnitude (c, 0, block) < most;
                if (! ok) { check (false, "bad output at " + juce::String (sr) + " Hz, round " + juce::String (round) + ", peak " + juce::String (buf.getMagnitude (0, block))); return; }
            }
        }
    }
    // silence in, silence out (after the tails)
    auto p = makeProcessor();
    juce::AudioBuffer<float> silence (2, 48000);
    silence.clear();
    check (run (*p, silence).getMagnitude (0, 48000) < 1.0e-7f, "silence makes noise");
}

static void testSession()
{
    std::cout << "State, presets, locks, voicings\n";
    auto p = makeProcessor();
    {
        // also in the texts that only this plug-in reads
        auto typed = [&] (const juce::String& id, const char* text) { auto& prm = p->param (id); return prm.convertFrom0to1 (prm.getValueForText (text)); };
        check (std::abs (typed (ids::reverbDecay, "2,5 s") - 2.5f) < 0.01f
               && std::abs (typed (ids::reverbDecay, "1,200 ms") - 1.2f) < 0.01f
               && std::abs (typed (ids::tuneFormant, "-3,5 st") + 3.5f) < 0.01f
               && std::abs (typed (ids::refPitch, "442,5") - 442.5f) < 0.06f
               && std::abs (typed (ids::outputGain, "3,5") - 3.5f) < 0.01f, "typed values take a decimal comma");
    }
    juce::Random rng (4);
    for (auto* prm : p->getParameters()) prm->setValueNotifyingHost (rng.nextFloat());
    juce::MemoryBlock state;
    p->getStateInformation (state);
    auto q = makeProcessor();
    q->setStateInformation (state.getData(), (int) state.getSize());
    for (int i = 0; i < p->getParameters().size(); ++i)
    {
        auto* a = dynamic_cast<juce::RangedAudioParameter*> (p->getParameters()[i]);
        auto* b = dynamic_cast<juce::RangedAudioParameter*> (q->getParameters()[i]);
        check (std::abs (a->convertFrom0to1 (a->getValue()) - b->convertFrom0to1 (b->getValue())) < 0.02f, "state: " + a->getParameterID());
    }
    check (q->getLatencySamples() == p->getEngine().getLatencySamples() || q->getLatencySamples() == q->getEngine().getLatencySamples(), "latency after restoring");

    // presets: every one loads, changes something and sounds
    const auto voice = TestVoice::phrase (48000.0, { 57, 60, 64, 62 }, 0.4, 10.0, 20.0, true);
    auto r = makeProcessor();
    const auto& presets = r->presets.getPresets();
    int factory = 0;
    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (! presets[(size_t) i].isFactory) continue;
        ++factory;
        r->presets.loadPreset (i);
        r->prepareToPlay (48000.0, 512);
        const auto out = run (*r, voice);
        const float level = rmsDb (out, 0, out.getNumSamples()) - rmsDb (voice, 0, voice.getNumSamples());
        if (! allFinite (out) || std::abs (level) > 9.0f) std::cout << "  " << presets[(size_t) i].name << ": level " << juce::String (level, 1) << " dB\n";
        check (allFinite (out) && std::abs (level) < 9.0f, "preset " + presets[(size_t) i].name);
    }
    std::cout << "  " << factory << " factory presets\n";

    // locks: the key survives a preset, an unlocked group does not
    setParam (*r, ids::root, 5.0f);
    setParam (*r, ids::outputGain, 4.0f);
    r->setLocked (Lock::key, true);
    r->setLocked (Lock::output, false);
    r->presets.loadPreset (0);
    check (r->param (ids::root).convertFrom0to1 (r->param (ids::root).getValue()) > 4.5f, "the key lock does not hold");
    check (std::abs (r->param (ids::outputGain).convertFrom0to1 (r->param (ids::outputGain).getValue())) < 0.01f, "an unlocked output gain survives a preset");
    r->setLocked (Lock::key, false);
    r->presets.loadPreset (0);
    check (r->param (ids::root).getValue() < 0.01f, "an unlocked key survives a preset");

    setParam (*r, ids::scale, 1.0f);
    r->applyVoicing (0);
    const auto s = r->readSettings();
    check (s.harmonies.voices[0].on && s.harmonies.voices[1].on && s.harmonies.voices[0].interval == 2 && s.harmonies.voices[2].interval == 4 && ! s.harmonies.voices[4].on, "voicing");
}

/** Every factory preset: loads, leaves the locked settings alone, stays near the level of the dry voice, never overshoots. */
static void testPresets()
{
    std::cout << "Factory presets: level against the dry voice, peaks, CPU\n";
    constexpr double sr = 48000.0;
    const auto in = TestVoice::phrase (sr, { 57, 60, 64, 62, 60, 57, 0, 59 }, 0.45, 20.0, 25.0, true);
    const int n = in.getNumSamples();
    auto p = makeProcessor (sr);
    setParam (*p, ids::root, 9.0f);
    setParam (*p, ids::scale, 2.0f);
    juce::StringArray names;
    for (int i = 0; i < (int) p->presets.getPresets().size(); ++i)
    {
        if (! p->presets.getPresets()[(size_t) i].isFactory) continue;
        const auto name = p->presets.getPresets()[(size_t) i].name;
        check (! names.contains (name), name + ": name used twice");
        names.add (name);
        p->presets.loadPreset (i);
        check (choice (*p, ids::root) == 9 && choice (*p, ids::scale) == 2, name + " changed the key");
        p->applyPendingChanges();
        p->reset();
        juce::MidiBuffer midi;
        if (isOn (*p, ids::midiOn)) for (int k : { 57, 60, 64 }) midi.addEvent (juce::MidiMessage::noteOn (1, k, 0.8f), 10);
        const auto before = juce::Time::getHighResolutionTicks();
        const auto out = run (*p, in, 512, midi);
        const double seconds = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - before);
        const float level = 10.0f * std::log10 ((std::pow (10.0f, rmsDb (out, 0, n, 0) * 0.1f) + std::pow (10.0f, rmsDb (out, 0, n, 1) * 0.1f)) * 0.5f) - rmsDb (in, 0, n);
        const float side = rmsDb (out, 0, n, 0) - rmsDb (out, 0, n, 1);
        std::cout << "  " << name.paddedRight (' ', 22) << juce::String (level, 1).paddedLeft (' ', 6) << " dB, peak " << juce::String (peakDb (out), 1) << " dB, CPU " << juce::String (100.0 * seconds * sr / n, 1) << " %\n";
        check (allFinite (out), name + " is not finite");
        check (peakDb (out) < 0.05f, name + " overshoots: " + juce::String (peakDb (out), 2));
        check (std::abs (level) < 3.0f, name + " is " + juce::String (level, 1) + " dB off the dry voice");
        check (std::abs (side) < 2.5f, name + " leans to one side: " + juce::String (side, 1) + " dB");
    }
}

/** Clicks and drags every control of every page: values move, gestures are balanced, undo brings everything back. */
static void testUi()
{
    std::cout << "Editor: every control answers the mouse\n";
    struct Gestures : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override { ++changes; }
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int i) override { ++open[i]; ++begun; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int i) override { --open[i]; }
        std::map<int, int> open;
        int begun = 0, changes = 0;
    } gestures;
    auto p = makeProcessor();
    p->addListener (&gestures);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    auto* editor = dynamic_cast<StVoxEditor*> (ed.get());
    check (editor != nullptr, "no editor");
    if (editor == nullptr) return;
    ed->setSize (StVoxEditor::designWidth, StVoxEditor::designHeight);

    int tried = 0;
    auto act = [&] (juce::Component& c, juce::Point<float> at, juce::Point<float> by, int clicks = 1)
    {
        const auto now = juce::Time::getCurrentTime();
        auto event = [&] (juce::Point<float> q, bool moved, bool down)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), q, down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     &c, &c, now, at, now, clicks, moved);
        };
        c.mouseMove (event (at, false, false));
        c.mouseDown (event (at, false, true));
        if (! by.isOrigin()) for (float f : { 0.3f, 0.7f, 1.0f }) c.mouseDrag (event (at + by * f, true, true));
        c.mouseUp (event (at + by, ! by.isOrigin(), true));
        if (clicks == 2) c.mouseDoubleClick (event (at, false, true));
        ++tried;
    };
    std::function<void (juce::Component&)> visit = [&] (juce::Component& c)
    {
        if (! c.isVisible() || c.getWidth() < 2 || c.getHeight() < 2) return;
        const auto middle = c.getLocalBounds().toFloat().getCentre();
        if (c.isEnabled())
        {
            if (auto* drag = dynamic_cast<DragControl*> (&c))
            {
                const int before = gestures.changes;
                juce::ignoreUnused (drag);
                const juce::Point<float> by (70.0f, 0.0f);         // a list of three needs 60 for its next entry
                act (c, middle, by);
                act (c, middle, by * -2.0f);
                check (gestures.changes > before, "a slider on " + c.getParentComponent()->getLocalBounds().toString() + " does not move");
                act (c, middle, {}, 2);
            }
            else if (dynamic_cast<TogglePill*> (&c) != nullptr || dynamic_cast<SlideSwitch*> (&c) != nullptr)
            {
                // twice: on and off again
                const int before = gestures.changes;
                for (int i = 0; i < 2; ++i) act (c, dynamic_cast<SlideSwitch*> (&c) != nullptr ? middle.withY (i == 0 ? 6.0f : (float) c.getHeight() - 6.0f) : middle, {});
                check (gestures.changes > before, "a switch does nothing");
            }
            else if (dynamic_cast<ChoiceRow*> (&c) != nullptr || dynamic_cast<IconTabs*> (&c) != nullptr)
            {
                const int before = gestures.changes;
                for (float f : { 0.9f, 0.1f }) act (c, { (float) c.getWidth() * f, (float) c.getHeight() - 10.0f }, {});
                check (gestures.changes > before, "a choice does nothing");
            }
            else if (dynamic_cast<HarmonyStage*> (&c) != nullptr || dynamic_cast<PitchDisplay*> (&c) != nullptr || dynamic_cast<DynamicsDisplay*> (&c) != nullptr || dynamic_cast<SpectrumDisplay*> (&c) != nullptr)
                for (float x = 10.0f; x < (float) c.getWidth(); x += 37.0f)
                    for (float y = 70.0f; y < (float) c.getHeight(); y += 31.0f) act (c, { x, y }, { 14.0f, -9.0f });
        }
        for (int i = 0; i < c.getNumChildComponents(); ++i) visit (*c.getChildComponent (i));
    };
    auto settle = [] { st::pumpMessages (0.08); };      // timers and async updates
    for (int section = 0; section < 3; ++section)
        for (int module = 0; module < (section == 0 ? (int) style::Module::count : 1); ++module)
        {
            p->uiState.setProperty ("section", section, nullptr);
            p->uiState.setProperty ("module", module, nullptr);
            p->undoManager.clearUndoHistory();
            ed.reset();
            ed.reset (p->createEditor());
            ed->setSize (StVoxEditor::designWidth, StVoxEditor::designHeight);
            ed->setVisible (true);
            settle();
            visit (*ed);
            settle();
            run (*p, TestVoice::phrase (48000.0, { 57 }, 0.2));
        }
    for (auto& [index, count] : gestures.open) check (count == 0, "unbalanced gesture: " + p->getParameters()[index]->getName (64));
    p->apvts.copyState();           // parameters reach the undo history on a timer: do it now
    check (p->undoManager.canUndo(), "nothing to undo");
    std::cout << "  " << tried << " clicks and drags, " << gestures.begun << " gestures, all closed\n";
    ed.reset();
    p->removeListener (&gestures);
}

/** The preset browser: groups, search, favourites that every window shares, stepping; and moving a module by its card. */
static void testBrowser()
{
    std::cout << "Preset browser, favourites, dragging a module\n";
    juce::PropertySet stars;
    Favorites::testStore = &stars;
    auto p = makeProcessor();
    const auto& all = p->presets.getPresets();
    auto named = [&all] (const char* name) { for (int i = 0; i < (int) all.size(); ++i) if (all[(size_t) i].isFactory && all[(size_t) i].name == name) return i; return -1; };
    {
        PresetBrowser b (*p);
        const auto size = st::Popover::totalSize (PresetBrowser::panelWidth, PresetBrowser::panelHeight);
        b.setSize (size.x, size.y);
        check (b.getShown().size() == all.size(), "All does not show every preset");
        b.showGroup ("Spoken");
        check (b.getShown().size() == 2, "Spoken shows " + juce::String ((int) b.getShown().size()));
        b.step (1);
        check (p->presets.getCurrentIndex() == b.getShown()[0], "stepping does not load the first preset");
        b.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        b.keyPressed (juce::KeyPress (juce::KeyPress::downKey));
        check (p->presets.getCurrentIndex() == b.getShown()[1], "the arrow keys do not stop at the end of the list");
        b.setSearch ("harm GOSPEL");
        check (b.getShown().size() == 1 && b.getShown()[0] == named ("Gospel Seventh"), "the search does not find a preset by name and category");
        b.setSearch ("no such preset");
        check (b.getShown().empty(), "the search finds nothing that isn't there");
        b.step (1);                         // nothing to step to: must not crash
        Favorites::set (all[(size_t) named ("Velvet Soul")], true);
    }
    {
        auto other = makeProcessor();
        PresetBrowser b (*other);
        b.showGroup ("Favorites");
        check (b.getShown().size() == 1 && b.getShown()[0] == named ("Velvet Soul"), "a favourite is not there in another window");
    }
    Favorites::testStore = nullptr;

    // one click sets the key or the monitoring of every instance, and nothing else
    {
        auto q = makeProcessor(), r = makeProcessor();
        setParam (*p, ids::root, 4.0f); setParam (*p, ids::scale, 1.0f); setParam (*p, ids::refPitch, 442.0f); setParam (*p, ids::monitoring, 0.0f); setParam (*p, ids::inputGain, 3.0f);
        p->copyToAllInstances (Lock::key);
        for (auto* x : { q.get(), r.get() })
        {
            check (choice (*x, ids::root) == 4 && choice (*x, ids::scale) == 1 && std::abs (raw (*x, ids::refPitch) - 442.0f) < 0.01f, "another instance did not take over the key");
            check (x->isMixing() && std::abs (raw (*x, ids::inputGain)) < 0.01f, "copying the key changed something else");
        }
        p->copyToAllInstances (Lock::monitoring);
        check (! q->isMixing() && ! r->isMixing(), "another instance did not take over the monitoring");
    }

    p->presets.loadPreset (0);
    p->uiState.setProperty ("section", 0, nullptr);
    p->undoManager.clearUndoHistory();
    std::unique_ptr<juce::AudioProcessorEditor> ed (p->createEditor());
    ed->setSize (StVoxEditor::designWidth, StVoxEditor::designHeight);
    auto& editor = dynamic_cast<StVoxEditor&> (*ed);
    editor.driveFramesManually();
    for (int i = 0; i < 30; ++i) editor.stepFrame (1.0 / 60.0);
    ModuleCard* card = nullptr;
    std::function<void (juce::Component&)> search = [&] (juce::Component& c)
    {
        if (auto* m = dynamic_cast<ModuleCard*> (&c); m != nullptr && m->getModule() == ModuleId::eq) card = m;
        for (auto* child : c.getChildren()) search (*child);
    };
    search (*ed);
    check (card != nullptr, "no EQ card");
    if (card == nullptr) return;
    const auto now = juce::Time::getCurrentTime();
    const juce::Point<float> grip (60.0f, 24.0f);
    const auto start = card->getPosition();
    auto event = [&] (float x, bool moved)
    {
        // the card follows the pointer, so its own coordinates change while it is dragged
        const juce::Point<float> at = grip.translated (x - (float) (card->getX() - start.x), 0.0f), down = grip.translated ((float) (start.x - card->getX()), 0.0f);
        return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, card, card, now, down, now, 1, moved);
    };
    card->mouseDown (event (0.0f, false));
    for (float x = 0.0f; x >= -520.0f; x -= 20.0f) { card->mouseDrag (event (x, true)); editor.stepFrame (1.0 / 60.0); }
    card->mouseUp (event (-520.0f, true));
    for (int i = 0; i < 40; ++i) editor.stepFrame (1.0 / 60.0);
    check (p->getModuleOrder().placeOf (ModuleId::eq) == 0, "the dragged card is at place " + juce::String (p->getModuleOrder().placeOf (ModuleId::eq)));
    p->apvts.copyState();
    check (p->undoManager.undo() && p->getModuleOrder().toNumber() == 0, "moving a module can't be undone");
    for (int i = 0; i < 40; ++i) editor.stepFrame (1.0 / 60.0);
    check (std::abs (card->getX() - start.x) <= 1, "the card does not go back to its place");
}

/** An editor without a screen: audio and frames advance together, 60 frames a second. */
struct Window
{
    std::unique_ptr<StVoxProcessor> p = makeProcessor (48000.0, 400);
    std::unique_ptr<juce::AudioProcessorEditor> owned;
    StVoxEditor* ed = nullptr;
    juce::Image image;
    const juce::AudioBuffer<float> voice = TestVoice::phrase (48000.0, { 57, 59, 60, 64, 62, 57, 0, 55, 57, 60, 67, 64 }, 0.42, 28.0, 38.0, true);
    int pos = 0;

    explicit Window (int section, int module = 0)
    {
        p->uiState.setProperty ("section", section, nullptr);
        p->uiState.setProperty ("module", module, nullptr);
        for (auto& id : { ids::tuneOn, ids::delayOn, ids::reverbOn, ids::modOn, ids::doublerOn }) setParam (*p, id, 1.0f);
        setParam (*p, ids::root, 9.0f); setParam (*p, ids::scale, 2.0f); setParam (*p, ids::tuneSpeed, 62.0f);
        setParam (*p, ids::essAmount, 55.0f); setParam (*p, ids::optoAmount, 52.0f); setParam (*p, ids::satMix, 35.0f); setParam (*p, ids::gateOpen, -38.0f);
        p->applyVoicing (3);
        p->applyPendingChanges();
        owned.reset (p->createEditor());
        ed = dynamic_cast<StVoxEditor*> (owned.get());
        ed->setSize (StVoxEditor::designWidth, StVoxEditor::designHeight);
        ed->driveFramesManually();
        // ARGB, the graphics card's own format. On Windows a picture is read back from the card after every paint (which also
        // waits until it has finished drawing); an RGB one is converted pixel by pixel on the way, about 20 ms at this size.
        image = juce::Image (juce::Image::ARGB, 2 * ed->getWidth(), 2 * ed->getHeight(), true);
    }
    void audio()
    {
        juce::MidiBuffer midi;
        for (int half = 0; half < 2; ++half)
        {
            juce::AudioBuffer<float> b (2, 400);
            for (int i = 0; i < 400; ++i, pos = (pos + 1) % voice.getNumSamples()) for (int c = 0; c < 2; ++c) b.setSample (c, i, voice.getSample (c, pos));
            p->processBlock (b, midi);
        }
    }
    void play (double seconds) { for (int i = 0; i < (int) (seconds * 60.0); ++i) { audio(); ed->stepFrame (1.0 / 60.0); } }
    void paint()
    {
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (2.0f));
        ed->paintEntireComponent (g, true);
    }
};

static void settle (double seconds = 0.08) { st::pumpMessages (seconds); }

template <typename Type>
static Type* findChild (juce::Component& root)
{
    if (auto* t = dynamic_cast<Type*> (&root)) return t;
    for (auto* c : root.getChildren()) if (auto* t = findChild<Type> (*c)) return t;
    return nullptr;
}

template <typename Type>
static void everyChild (juce::Component& root, const std::function<void (Type&)>& fn)
{
    if (auto* t = dynamic_cast<Type*> (&root)) fn (*t);
    for (auto* c : juce::Array<juce::Component*> (root.getChildren())) everyChild<Type> (*c, fn);
}

/** Everything that opens over the window: it shows, the window still paints, and it closes the way it should. */
static void testPopovers()
{
    Window w (0);
    w.play (0.5);
    auto& e = *w.ed;
    auto& content = e.getContent();
    auto escape = [] (juce::Component* c) { if (c != nullptr) c->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)); settle(); };
    auto clickElsewhere = [&] { e.mouseDown (st::testing::mouseEvent (e.getCorrection(), { 500.0f, 200.0f })); settle(); };
    auto shows = [&] (juce::Component* c, const char* what)
    {
        for (int i = 0; i < 40; ++i) { w.audio(); e.stepFrame (1.0 / 60.0); }
        check (c != nullptr && c->isVisible() && c->getAlpha() > 0.98f, juce::String (what) + " does not open");
        if (c != nullptr) check (content.getLocalBounds().intersects (content.getLocalArea (c, c->getLocalBounds())), juce::String (what) + " is outside the window");
        w.paint();
    };
    for (int way = 0; way < 2; ++way)
    {
        e.getUtility().onEditScale();
        auto* scale = findChild<ScalePopover> (e);
        shows (scale, "scale notes");
        check (scale == nullptr || content.getLocalBounds().contains (scale->getPanelBounds() + scale->getPosition()), "the scale notes are cut off");
        if (way == 0) escape (scale); else clickElsewhere();
        check (findChild<ScalePopover> (e) == nullptr, "scale notes stay open");

        e.openPresets();
        auto* browser = e.getPresetBrowser();
        shows (browser, "presets");
        check (browser == nullptr || content.getLocalBounds().contains (browser->getPanelBounds() + browser->getPosition()), "the presets are cut off");
        if (way == 0) escape (browser); else clickElsewhere();
        check (e.getPresetBrowser() == nullptr, "presets stay open");
    }
    // one closes the other
    e.openPresets();
    e.getUtility().onEditScale();
    check (e.getPresetBrowser() == nullptr && findChild<ScalePopover> (e) != nullptr, "presets and scale notes are open together");
    e.openPresets();
    check (e.getPresetBrowser() != nullptr && findChild<ScalePopover> (e) == nullptr, "scale notes and presets are open together");
    clickElsewhere();

    // a click on a key of the popover edits the scale
    e.getUtility().onEditScale();
    if (auto* scale = findChild<ScalePopover> (e))
    {
        shows (scale, "scale notes");
        const int before = w.p->getScaleMask();
        const auto keys = scale->getContentBounds();
        st::testing::click (*scale, { (float) keys.getX() + (float) keys.getWidth() / 14.0f, (float) keys.getBottom() - 52.0f });
        check (w.p->getScaleMask() == (before ^ 1) && w.p->getScale() == Scale::custom, "a click on C does not take it out of the scale");

        // the button listens, a second click answers, and the likeliest keys can be clicked
        auto* ear = findChild<KeyEar> (e.getUtility());
        check (ear != nullptr, "no button to detect the key");
        if (ear != nullptr)
        {
            st::testing::click (*ear, ear->getLocalBounds().toFloat().getCentre());
            check (w.p->getKeyFinder().isListening(), "the button does not listen");
            w.play (7.0);
            w.paint();
            auto* progress = findChild<KeyProgress> (e.getUtility());
            check (progress != nullptr && progress->isVisible(), "no progress while it listens");
            st::testing::click (*ear, ear->getLocalBounds().toFloat().getCentre());
            w.p->storeDetectedKey();
            settle (0.2);
            shows (scale, "scale notes");
            check (! w.p->getKeyFinder().isListening(), "the button does not stop it");
            const auto second = w.p->getKeyFinder().getAnswers()[1];
            st::testing::click (*scale, { (float) keys.getX() + 0.47f * (float) keys.getWidth(), (float) keys.getBottom() - 12.0f });
            check (second.isValid() && w.p->getScale() == second.scale && w.p->getScaleMask() == second.mask(), "a click on a key found does not choose it");
        }
    }
    clickElsewhere();

    e.openMultiView();
    auto* multi = findChild<st::MultiView> (e);
    shows (multi, "multiview");
    settle (0.2);
    w.paint();
    if (multi != nullptr && multi->onClose) multi->onClose();
    settle();
    check (findChild<st::MultiView> (e) == nullptr, "multiview stays open");

    e.getHeader().showUndoHistory();
    check (e.getHeader().getUndoHistory() != nullptr, "undo history does not open");
    w.paint();
    st::TextPrompt::show (content, "Save preset", "Name", "Save", [] (const juce::String&) {});
    w.paint();
    check (findChild<st::TextPrompt> (e) != nullptr, "the save prompt does not open");
}

/** Nothing in the strip is cut off: every key, scale and reference pitch fits its place at full size. */
/** The card in the multiview: every size, the knobs, the notes that are sung. */
static void testCard()
{
    Window w (0);
    w.play (1.0);
    st::testing::checkCard (*w.p, [] (bool ok, const juce::String& what) { check (ok, what); });

    // a fresh ST Vox has Tune off: its card follows the voice all the same, and only while there is one
    StVoxProcessor& p = *w.p;
    for (auto& id : { ids::tuneOn, ids::doublerOn, ids::harmoniesOn }) setParam (p, id, 0.0f);
    w.ed = nullptr;
    w.owned.reset();
    juce::MidiBuffer midi;
    int pos = 0;
    auto sung = [&] (double seconds, st::CardView* card)
    {
        const auto& history = p.getEngine().tune.history;
        const auto from = history.getWritten();
        for (int i = 0; i < (int) (seconds * 120.0); ++i)
        {
            juce::AudioBuffer<float> b (2, 400);
            for (int s = 0; s < 400; ++s, pos = (pos + 1) % w.voice.getNumSamples()) for (int c = 0; c < 2; ++c) b.setSample (c, s, w.voice.getSample (c, pos));
            p.processBlock (b, midi);
            if (card != nullptr && i % 2 == 0) card->tick (1.0 / 60.0);
        }
        int notes = 0;
        for (auto f = from; f < history.getWritten(); ++f) notes += history.read (f).inDb > 1.0f ? 1 : 0;
        return (double) notes / (double) juce::jmax (1u, history.getWritten() - from);
    };
    sung (2.0, nullptr);
    check (sung (2.0, nullptr) <= 0.0, "without a card, a display or Tune the pitch is followed for nothing");
    auto strip = p.createStripView();
    auto* card = dynamic_cast<st::CardView*> (strip.get());
    const double shown = sung (3.0, card);
    check (shown > 0.4, "the card shows no notes while Tune is off (" + juce::String (shown, 2) + ")");
    strip.reset();
    sung (1.5, nullptr);
    check (sung (2.0, nullptr) <= 0.0, "the pitch is still followed after the card has gone");
}

static void testStripText()
{
    Window w (0);
    const auto font = st::fonts::semibold (12.5f);
    int pills = 0;
    everyChild<KeyPill> (*w.ed, [&] (KeyPill& pill)
    {
        ++pills;
        const auto* choices = dynamic_cast<juce::AudioParameterChoice*> (&pill.getParameter());
        if (choices == nullptr) { check (false, "a pill without choices"); return; }
        for (auto& name : choices->choices)
        {
            const float room = (float) pill.getWidth() - 29.8f, need = st::fonts::stringWidth (font, name);
            check (need * 0.75f <= room, name + " does not fit its pill: " + juce::String (need, 1) + " px in " + juce::String (room, 1));
            if (need > room) std::cout << "  " << name << " is written narrower (" << juce::String (100.0f * room / need, 0) << " %)\n";
        }
    });
    check (pills == 2, "two pills in the strip, found " + juce::String (pills));
    everyChild<FillSlider> (*w.ed, [&] (FillSlider& s)
    {
        if (s.getWidth() > 0) check (st::fonts::stringWidth (st::fonts::semibold (11.2f), s.getParameter().getCurrentValueAsText()) < (float) s.getWidth(), "a value does not fit its field");
    });
}

/** The family's gestures on every value of every section and card: double-click types, Cmd- and Alt-click reset. */
static void testGestures()
{
    int tried = 0, values = 0;
    bool spread = false;
    for (int section = 0; section < 3; ++section)
        for (int module = 0; module < (section == 0 ? (int) style::Module::count : 1); ++module)
        {
            Window w (section, module);
            if (section == 1) { setParam (*w.p, ids::midiOn, 1.0f); setParam (*w.p, ids::midiUnison, 1.0f); }   // shows Spread too
            w.play (0.1);
            if (section + module == 0) tried += st::testing::checkGestures (*w.ed, [] (bool ok, const juce::String& what) { check (ok, what); });
            everyChild<DragControl> (*w.ed, [&] (DragControl& c)
            {
                if (! c.isEnabled() || ! c.isVisible() || c.getWidth() < 10 || c.getParentComponent() == nullptr || ! c.getParentComponent()->isVisible()) return;
                ++values;
                auto& prm = c.getParameter();
                spread = spread || prm.getParameterID() == ids::midiSpread;
                const auto at = c.getLocalBounds().toFloat().withTrimmedTop ((float) c.getHeight() * 0.5f).getCentre();
                st::testing::checkGesturesAt (c, at, prm, [] (bool ok, const juce::String& what) { check (ok, what); });
                const float before = prm.getValue(), def = prm.getDefaultValue();
                prm.setValueNotifyingHost (def > 0.5f ? 0.23f : 0.77f);
                st::testing::click (c, at, juce::ModifierKeys::altModifier);
                check (std::abs (prm.getValue() - def) < 1.0e-4f, prm.getName (64) + ": Alt-click resets");
                for (const char* typed : { "", "same" })
                {
                    prm.setValueNotifyingHost (prm.convertTo0to1 (prm.convertFrom0to1 (0.3337f)));
                    const float exact = prm.getValue();
                    st::testing::doubleClick (c, at);
                    auto* field = st::testing::openField (c);
                    if (field == nullptr) continue;
                    if (*typed == 0) field->setText ({}, false);
                    if (field->onReturnKey) field->onReturnKey();
                    check (std::abs (prm.getValue() - exact) < 1.0e-6f, prm.getName (64) + (*typed == 0 ? ": an emptied" : ": an untouched") + " field changes nothing, from " + prm.getText (exact, 32) + " to " + prm.getCurrentValueAsText());
                }
                prm.setValueNotifyingHost (before);
            });
            settle (0.02);
        }
    check (tried == 4, "three knobs and the reference pitch, found " + juce::String (tried));
    check (spread, "Spread of the harmonies is among the values");
    check (values > 40, "only " + juce::String (values) + " values found");
    std::cout << "  " << tried << " knobs and number boxes, " << values << " values in the sections: typing and resetting work\n";
}

/** The family's speeds (st::feel) on the controls and displays of our own, and the click that inverts a gain. */
static void testFeel()
{
    std::cout << "Editor: speeds of drags and the wheel, inverting a gain\n";
    constexpr int shift = juce::ModifierKeys::shiftModifier, command = juce::ModifierKeys::commandModifier;
    auto near = [] (float a, float b, float by) { return std::abs (a - b) <= by; };
    auto wheel = [] (juce::Component& c, juce::Point<float> at, float x, float y, int mods = 0, bool inertial = false)
    {
        c.mouseWheelMove (st::testing::mouseEvent (c, at, 1, mods), { x, y, false, inertial, inertial });
    };
    // one pixel at a time, with Shift from pixel `fineFrom` on
    auto drag = [] (juce::Component& c, juce::Point<float> at, juce::Point<float> by, int fineFrom = 10000, int mods = 0)
    {
        const int n = juce::roundToInt (juce::jmax (std::abs (by.x), std::abs (by.y)));
        c.mouseMove (st::testing::mouseEvent (c, at));
        c.mouseDown (st::testing::mouseEvent (c, at, 1, mods));
        for (int i = 1; i <= n; ++i) c.mouseDrag (st::testing::mouseEvent (c, at, 1, mods | (i > fineFrom ? shift : 0)).withNewPosition (at + by * ((float) i / (float) n)));
        c.mouseUp (st::testing::mouseEvent (c, at, 1, mods).withNewPosition (at + by));
    };
    auto steps = [] (StVoxProcessor& p) { p.apvts.copyState(); return p.undoManager.getUndoDescriptions().size(); };

    // fields
    Window w (0, (int) style::Module::eq);
    settle();
    auto& p = *w.p;
    FillSlider* gain = nullptr;
    everyChild<FillSlider> (*w.ed, [&] (FillSlider& f) { if (f.getParameter().getParameterID() == ids::eqOutput) gain = &f; });
    check (gain != nullptr, "the EQ has an output field");
    if (gain == nullptr) return;
    auto& output = gain->getParameter();
    const auto at = gain->bar().getCentre();
    const float perPixel = (output.getNormalisableRange().end - output.getNormalisableRange().start) / st::feel::pixelsFor (output);
    auto moved = [&] (juce::Point<float> by, int fineFrom = 10000)
    {
        setParam (p, ids::eqOutput, 0.0f);
        drag (*gain, at, by, fineFrom);
        return output.convertFrom0to1 (output.getValue());
    };
    check (perPixel <= 0.101f, "a field moves " + juce::String (perPixel, 3) + " dB per pixel");
    check (near (moved ({ 20.0f, 0.0f }), 20.0f * perPixel, 0.02f) && near (moved ({ 0.0f, -20.0f }), 20.0f * perPixel, 0.02f), "a field: right and up are the same way");
    check (near (moved ({ 50.0f, 0.0f }, 0), 10.0f * perPixel, 0.02f) && near (moved ({ 50.0f, 0.0f }, 25), 30.0f * perPixel, 0.02f), "a field: Shift is a fifth, also from the middle of a drag");
    auto turned = [&] (float x, float y, int mods, bool inertial = false)
    {
        setParam (p, ids::eqOutput, 0.0f);
        wheel (*gain, at, x, y, mods, inertial);
        return output.convertFrom0to1 (output.getValue());
    };
    check (near (turned (0.0f, 0.25f, 0), 0.2f, 0.001f) && near (turned (0.0f, 0.25f, shift), 0.05f, 0.001f) && near (turned (0.25f, 0.0f, shift), 0.05f, 0.001f), "a notch is 0.2 dB, with Shift a quarter, also when a Mac turns it sideways");
    check (near (turned (0.25f, 0.0f, 0), 0.0f, 0.001f) && near (turned (0.0f, 0.3f, 0, true), 0.0f, 0.001f), "a swipe to the side and a trackpad that runs on change nothing");
    setParam (p, ids::eqOutput, 0.0f);
    p.apvts.copyState();
    p.undoManager.clearUndoHistory();
    for (int i = 0; i < 5; ++i) wheel (*gain, at, 0.0f, 0.25f);
    check (steps (p) == 1 && near (raw (p, ids::eqOutput), 1.0f, 0.01f), "one turn of the wheel is one undo step");

    // what was typed counts as soon as something else is turned, as a step before it
    FillSlider* another = nullptr;
    everyChild<FillSlider> (*w.ed, [&] (FillSlider& f) { if (&f != gain && f.getParameter().getParameterID() == ids::eqScale) another = &f; });
    if (another != nullptr)
    {
        setParam (p, ids::eqOutput, 0.0f);
        p.apvts.copyState();
        p.undoManager.clearUndoHistory();
        st::testing::doubleClick (*gain, at);
        if (auto* field = st::testing::openField (*gain)) field->setText ("3", false);
        wheel (*another, another->bar().getCentre(), 0.0f, 0.25f);
        check (near (raw (p, ids::eqOutput), 3.0f, 0.001f) && ! gain->isTyping() && steps (p) == 2, "a typed value counts when the wheel turns another field: " + juce::String (raw (p, ids::eqOutput)) + ", " + juce::String (steps (p)) + " steps");
        p.undoManager.undo(); p.undoManager.undo();
    }
    else check (false, "the EQ has a scale field");

    // the points of the EQ
    SpectrumDisplay* eq = nullptr;
    everyChild<SpectrumDisplay> (*w.ed, [&] (SpectrumDisplay& d) { if (d.isVisible()) eq = &d; });
    check (eq != nullptr, "the EQ has a display");
    if (eq == nullptr) return;
    const auto bell = ids::eq (eqband::bell2, "gain"), bellHz = ids::eq (eqband::bell2, "freq"), bellQ = ids::eq (eqband::bell2, "q");
    auto pointOf = [&] (int band)
    {
        juce::Point<float> sum;
        int n = 0;
        for (float y = 20.0f; y < (float) eq->getHeight(); y += 2.0f)
            for (float x = 2.0f; x < (float) eq->getWidth(); x += 2.0f)
            {
                eq->mouseMove (st::testing::mouseEvent (*eq, { x, y }));
                if (eq->getTooltip().startsWith (eqband::name (band) + ":")) { sum += { x, y }; ++n; }
            }
        return n > 0 ? sum / (float) n : juce::Point<float>();
    };
    for (int b = 0; b < eqband::count; ++b) setParam (p, ids::eq (b, "on"), 1.0f);
    setParam (p, bell, 4.0f);
    w.play (0.2);
    auto dot = pointOf (eqband::bell2);
    check (! dot.isOrigin() && eq->getTooltip().isEmpty(), "the point of a bell is found");
    const float hz = raw (p, bellHz);
    drag (*eq, dot, { 50.0f, 0.0f });
    const float octaves = std::log2 (raw (p, bellHz) / hz);
    setParam (p, bellHz, hz); setParam (p, bell, 4.0f);
    drag (*eq, dot, { 50.0f, 0.0f }, 0);
    const float fine = std::log2 (raw (p, bellHz) / hz);
    setParam (p, bellHz, hz); setParam (p, bell, 4.0f);
    drag (*eq, dot, { 50.0f, 0.0f }, 25);
    const float half = std::log2 (raw (p, bellHz) / hz);
    check (octaves > 0.3f && near (fine, octaves * 0.2f, 0.01f) && near (half, octaves * 0.6f, 0.01f),
           "a point of the EQ: Shift is a fifth (" + juce::String (octaves, 3) + ", " + juce::String (fine, 3) + ", " + juce::String (half, 3) + " octaves)");
    setParam (p, bellHz, hz); setParam (p, bell, 4.0f);
    const float q = p.param (bellQ).getValue();
    wheel (*eq, dot, 0.0f, 0.25f);
    check (near (p.param (bellQ).getValue() - q, st::feel::wheelStep, 0.001f), "the wheel over a point: Q by " + juce::String (p.param (bellQ).getValue() - q, 4));

    // Shift + Cmd inverts
    p.apvts.copyState();
    p.undoManager.clearUndoHistory();
    st::testing::click (*eq, dot, shift | command);
    check (near (raw (p, bell), -4.0f, 0.001f) && steps (p) == 1 && near (raw (p, bellHz), hz, 0.5f), "Shift-Cmd-click inverts the gain in one step: " + juce::String (raw (p, bell)));
    p.undoManager.undo();
    check (near (raw (p, bell), 4.0f, 0.001f), "and one undo brings it back");
    w.play (0.1);
    eq->mouseDoubleClick (st::testing::mouseEvent (*eq, dot, 2, shift | command));
    check (near (raw (p, bell), 4.0f, 0.001f), "two quick ones are no double-click, which would reset it");
    const auto cut = pointOf (eqband::lowCut);
    const auto slope = ids::eq (eqband::lowCut, "slope");
    setParam (p, slope, 0.0f);
    w.play (0.1);
    for (int i = 0; i < 2; ++i) wheel (*eq, cut, 0.0f, 0.25f);
    wheel (*eq, cut, 0.0f, 0.3f, 0, true);
    check (choice (p, slope) == 2, "over a cut a notch is the next slope: " + juce::String (choice (p, slope)));
    p.apvts.copyState();
    p.undoManager.clearUndoHistory();
    st::testing::click (*eq, cut, shift | command);
    check (steps (p) == 0, "a cut has no gain to invert");

    // the lines of the gate, the band of the de-esser, a voice on the stage
    auto distance = [&] (juce::Component& c, juce::Point<float> from, juce::Point<float> by, const juce::String& id, const char* what)
    {
        auto& proc = dynamic_cast<StVoxProcessor&> (*c.findParentComponentOfClass<juce::AudioProcessorEditor>()->getAudioProcessor());
        auto& prm = proc.param (id);
        const auto& range = prm.getNormalisableRange();
        const bool log = id == ids::essHigh;
        const float before = prm.getValue();
        auto way = [&] (int fineFrom)
        {
            const float a = range.convertFrom0to1 (prm.getValue());
            drag (c, from, by, fineFrom);
            const float b = range.convertFrom0to1 (prm.getValue());
            prm.setValueNotifyingHost (before);
            return log ? std::log2 (b / a) : b - a;
        };
        const float all = way (10000), little = way (0);
        check (std::abs (all) > 1.0e-4f && near (little / all, 0.2f, 0.02f), juce::String (what) + ": Shift is a fifth (" + juce::String (all, 3) + ", " + juce::String (little, 3) + ")");
    };
    auto hit = [&] (juce::Component& c, const char* tip)
    {
        auto* t = dynamic_cast<juce::TooltipClient*> (&c);
        for (float y = 10.0f; y < (float) c.getHeight(); y += 2.0f)
            for (float x = 4.0f; x < (float) c.getWidth(); x += 4.0f)
            {
                c.mouseMove (st::testing::mouseEvent (c, { x, y }));
                if (t->getTooltip().startsWith (tip)) return juce::Point<float> (x, y);
            }
        check (false, juce::String ("nothing says ") + tip);
        return juce::Point<float>();
    };
    struct Line { style::Module module; const char* tip; juce::String id; juce::Point<float> by; };
    for (const auto& line : { Line { style::Module::gate, "Open:", ids::gateOpen, { 0.0f, -50.0f } }, Line { style::Module::deEsser, "Edge of", ids::essHigh, { 50.0f, 0.0f } } })
    {
        Window page (0, (int) line.module);
        settle();
        setParam (*page.p, ids::essLink, 0.0f);
        page.play (0.1);
        everyChild<DynamicsDisplay> (*page.ed, [&] (DynamicsDisplay& d)
        {
            if (! d.isVisible()) return;
            auto from = hit (d, line.tip);
            if (line.id == ids::essHigh)                  // the right one of the two edges
                for (float x = (float) d.getWidth(); x > 0.0f; x -= 2.0f)
                {
                    d.mouseMove (st::testing::mouseEvent (d, { x, from.y }));
                    if (d.getTooltip().startsWith (line.tip)) { from.x = x; break; }
                }
            distance (d, from, line.by, line.id, line.tip);
        });
    }
    Window stage (1);
    settle();
    stage.play (1.0);
    if (auto* s = findChild<HarmonyStage> (*stage.ed)) distance (*s, hit (*s, "The lead vocal"), { 0.0f, -40.0f }, ids::mainLevel, "the lead on the stage");

    // a point beyond the display's range is drawn at its edge: moving it sideways leaves its gain alone
    setParam (p, bellHz, hz); setParam (p, bell, 20.0f);
    w.play (0.2);
    drag (*eq, pointOf (eqband::bell2), { 50.0f, 0.0f });
    check (near (raw (p, bell), 20.0f, 0.1f), "a point beyond the edge, moved sideways, keeps its gain: " + juce::String (raw (p, bell)));
    drag (*eq, pointOf (eqband::bell2), { 0.0f, 40.0f });
    check (raw (p, bell) < 19.0f && raw (p, bell) > 10.0f, "and comes down from there: " + juce::String (raw (p, bell)));

    // linked voices follow each other on the wheel, too
    setParam (*stage.p, ids::pairLink (0), 1.0f);
    stage.play (0.1);
    FillSlider* pan = nullptr;
    const auto one = ids::voice (0, "pan"), other = ids::voice (1, "pan");
    everyChild<DragControl> (*stage.ed, [&] (DragControl& c) { if (c.getParameter().getParameterID() == one || c.getParameter().getParameterID() == other) pan = dynamic_cast<FillSlider*> (&c); });
    check (pan != nullptr, "a harmony has a pan field");
    if (pan == nullptr) return;
    stage.p->apvts.copyState();
    stage.p->undoManager.clearUndoHistory();
    const float panBefore = raw (*stage.p, one);
    for (int i = 0; i < 3; ++i) wheel (*pan, pan->bar().getCentre(), 0.0f, 0.25f);
    check (! near (raw (*stage.p, one), panBefore, 0.5f) && near (raw (*stage.p, one), -raw (*stage.p, other), 0.01f) && steps (*stage.p) == 1,
           "the wheel moves both voices of a pair, as one undo step: " + juce::String (raw (*stage.p, one)) + ", " + juce::String (raw (*stage.p, other)));
}

/** The handles of the displays and the stage that stand for one value: what their tooltips begin with, and a value in the middle. `down`:
    the value falls as the handle goes up. */
struct DisplayHandle { int section, module; const char* tip; juce::String id; float from; const char* text; bool down = false; };
static std::vector<DisplayHandle> handles()
{
    using M = style::Module;
    return { { 0, (int) M::gate, "Open:", ids::gateOpen, -40.0f, "-31.5 dB" }, { 0, (int) M::gate, "Close:", ids::gateClose, -60.0f, "-52 dB" },
             { 0, (int) M::compressor, "Threshold:", ids::optoAmount, 60.0f, "42 %", true },
             { 0, (int) M::deEsser, "Edge of", ids::essLow, 3000.0f, "2.5 kHz" }, { 0, (int) M::deEsser, "Edge of", ids::essHigh, 9000.0f, "12 kHz" },
             { 0, (int) M::saturation, "Low Cut:", ids::satLowCut, 200.0f, "350 Hz" }, { 1, 0, "The lead vocal", ids::mainLevel, -14.0f, "-3.5 dB" } };
}

/** The part of a display whose tooltip begins like this, and where: near its left end, or its right one. */
static std::pair<juce::Component*, juce::Point<float>> findHandle (juce::Component& root, const juce::String& tip, bool fromRight = false)
{
    std::pair<juce::Component*, juce::Point<float>> found { nullptr, {} };
    everyChild<juce::Component> (root, [&] (juce::Component& c)
    {
        auto* t = dynamic_cast<juce::TooltipClient*> (&c);
        if (found.first != nullptr || t == nullptr || ! c.isVisible() || (dynamic_cast<Display*> (&c) == nullptr && dynamic_cast<HarmonyStage*> (&c) == nullptr)) return;
        for (float x = 4.0f; x < (float) c.getWidth(); x += 4.0f)
            for (float y = 10.0f; y < (float) c.getHeight(); y += 2.0f)
            {
                const juce::Point<float> at (fromRight ? (float) c.getWidth() - x : x, y);
                c.mouseMove (st::testing::mouseEvent (c, at));
                if (t->getTooltip().startsWith (tip)) { found = { &c, at.translated (fromRight ? -2.0f : 2.0f, 0.0f) }; return; }
            }
    });
    return found;
}

/** Handles, lines and points answer like a knob: double-click types, Cmd- and Alt-click reset, a right-click moves nothing. */
static void testHandles()
{
    std::cout << "Editor: the handles of the displays answer like a knob\n";
    constexpr int shift = juce::ModifierKeys::shiftModifier, command = juce::ModifierKeys::commandModifier, alt = juce::ModifierKeys::altModifier, right = juce::ModifierKeys::rightButtonModifier;
    auto near = [] (float a, float b, float by) { return std::abs (a - b) <= by; };
    auto drag = [] (juce::Component& c, juce::Point<float> at, juce::Point<float> by, int mods = 0, int clicks = 1)
    {
        c.mouseDown (st::testing::mouseEvent (c, at, clicks, mods));
        for (int i = 1; i <= 20; ++i) c.mouseDrag (st::testing::mouseEvent (c, at, clicks, mods).withNewPosition (at + by * ((float) i / 20.0f)));
        c.mouseUp (st::testing::mouseEvent (c, at, clicks, mods).withNewPosition (at + by));
    };
    auto wheel = [] (juce::Component& c, juce::Point<float> at, float y, int mods = 0) { c.mouseWheelMove (st::testing::mouseEvent (c, at, 1, mods), { 0.0f, y, false, false, false }); };
    auto enter = [] (juce::Component& c, const char* text)
    {
        auto* field = st::testing::openField (c);
        if (field == nullptr) return false;
        if (text != nullptr) field->setText (text, false);
        field->onReturnKey();
        settle (0.02);
        return st::testing::openField (c) == nullptr;
    };
    auto clean = [] (StVoxProcessor& p) { p.apvts.copyState(); p.undoManager.clearUndoHistory(); };
    auto steps = [] (StVoxProcessor& p) { p.apvts.copyState(); return p.undoManager.getUndoDescriptions().size(); };

    for (const auto& h : handles())
    {
        Window w (h.section, h.module);
        settle();
        auto& p = *w.p;
        setParam (p, ids::essLink, 0.0f);
        auto& prm = p.param (h.id);
        const auto name = prm.getName (48);
        juce::Component* c = nullptr;
        juce::Point<float> at;
        auto ready = [&] { setParam (p, h.id, h.from); clean (p); w.play (0.7); std::tie (c, at) = findHandle (*w.ed, h.tip, h.id == ids::essHigh); return c != nullptr; };
        if (! ready()) { check (false, name + ": no handle"); continue; }
        const float from = prm.getValue();
        st::testing::doubleClick (*c, at);
        check (st::testing::openField (*c) != nullptr && juce::exactlyEqual (prm.getValue(), from), name + ": a double-click opens a field and changes nothing");
        check (enter (*c, nullptr) && juce::exactlyEqual (prm.getValue(), from), name + ": an untouched field changes nothing");
        st::testing::doubleClick (*c, at);
        check (enter (*c, "") && juce::exactlyEqual (prm.getValue(), from), name + ": an emptied field changes nothing");
        st::testing::doubleClick (*c, at);
        check (enter (*c, h.text) && near (prm.getValue(), prm.convertTo0to1 (prm.convertFrom0to1 (prm.getValueForText (h.text))), 1.0e-4f) && ! near (prm.getValue(), from, 0.005f) && steps (p) == 1,
               name + ": the typed value counts, as one step: " + prm.getCurrentValueAsText() + ", " + juce::String (steps (p)));
        ready();
        st::testing::doubleClick (*c, at);
        drag (*c, at, { 30.0f, 30.0f }, 0, 3);
        check (st::testing::openField (*c) == nullptr && ! near (prm.getValue(), from, 0.005f) && steps (p) == 1, name + ": the third press of a triple click drags, and the field goes");
        for (int mods : { command, alt })
        {
            ready();
            st::testing::click (*c, at, mods);
            c->mouseDoubleClick (st::testing::mouseEvent (*c, at, 2, mods));
            check (near (prm.getValue(), prm.getDefaultValue(), 1.0e-4f) && steps (p) == 1 && st::testing::openField (*c) == nullptr, name + (mods == alt ? ": Alt" : ": Cmd") + "-click resets: " + prm.getCurrentValueAsText());
        }
        ready();
        c->mouseExit (st::testing::mouseEvent (*c, at));
        c->mouseMove (st::testing::mouseEvent (*c, { (float) c->getWidth() - 3.0f, 3.0f }));
        check (dynamic_cast<juce::TooltipClient&> (*c).getTooltip().isEmpty() && c->getMouseCursor() == juce::MouseCursor::NormalCursor, name + ": tooltip and pointer go with the mouse");
        ready();
        wheel (*c, at, 0.25f);
        check ((prm.getValue() > from) != h.down && steps (p) == 1, name + ": a notch of the wheel: " + prm.getCurrentValueAsText());
        if (h.section == 0 && h.module != (int) style::Module::deEsser)
        {
            // the line can be taken anywhere along it
            const bool upright = h.module == (int) style::Module::saturation;
            ready();
            auto* tip = dynamic_cast<juce::TooltipClient*> (c);
            auto line = at;
            for (float y = 10.0f; ! upright && y < (float) c->getHeight(); y += 1.0f) { c->mouseMove (st::testing::mouseEvent (*c, { 800.0f, y })); if (tip->getTooltip().startsWith (h.tip)) { line = { 800.0f, y }; break; } }
            if (upright) line.y = 250.0f;
            st::testing::click (*c, line, command);
            check (line != at && near (prm.getValue(), prm.getDefaultValue(), 1.0e-4f), name + ": Cmd-click far along the line");
        }
        // the menu comes with a message, which finds the window gone: none opens here
        ready();
        drag (*c, at, { 30.0f, 30.0f }, right);
        check (juce::exactlyEqual (prm.getValue(), from), name + ": the right button moves nothing");
        w.owned.reset();
    }

    // the band of the de-esser: linked edges go together, by drag, wheel and keyboard
    {
        Window w (0, (int) style::Module::deEsser);
        settle();
        auto& p = *w.p;
        auto low = [&] { return raw (p, ids::essLow); };
        auto high = [&] { return raw (p, ids::essHigh); };
        auto ready = [&] (const char* tip, bool linked) { setParam (p, ids::essLink, linked ? 1.0f : 0.0f); setParam (p, ids::essLow, 4000.0f); setParam (p, ids::essHigh, 8000.0f); clean (p); w.play (0.1); return findHandle (*w.ed, tip); };
        auto [c, at] = ready ("Edge of", true);
        if (c == nullptr) { check (false, "the de-esser has an edge"); return; }
        st::testing::doubleClick (*c, at);
        check (enter (*c, "5 kHz") && near (low(), 5000.0f, 10.0f) && near (high(), 10000.0f, 20.0f) && steps (p) == 1, "a typed edge takes the linked one along: " + juce::String (low()) + ", " + juce::String (high()));
        at = ready ("Edge of", true).second;
        for (int i = 0; i < 10; ++i) wheel (*c, at, 0.25f);
        check (low() > 4300.0f && near (high() / low(), 2.0f, 0.01f) && steps (p) == 1, "so does the wheel: " + juce::String (low()) + ", " + juce::String (high()));
        at = ready ("Drag to move", false).second;
        wheel (*c, at, 0.25f);
        check (low() > 4010.0f && near (high() / low(), 2.0f, 0.01f) && steps (p) == 1, "the wheel moves the whole band: " + juce::String (low()) + ", " + juce::String (high()));
        at = ready ("Drag to move", false).second;
        st::testing::doubleClick (*c, at);
        check (st::testing::openField (*c) == nullptr && near (low(), 5000.0f, 2.0f) && near (high(), 11000.0f, 5.0f), "the band between them has two values: a double-click resets it");
        at = ready ("Edge of", false).second;
        for (int i = 0; i < 200; ++i) wheel (*c, at, 0.25f);
        check (near (low(), 6400.0f, 10.0f) && near (high(), 8000.0f, 1.0f), "one edge stops before the other: " + juce::String (low()));
    }

    // the closing line stops at the opening one
    {
        Window w (0, (int) style::Module::gate);
        settle();
        setParam (*w.p, ids::gateOpen, -40.0f); setParam (*w.p, ids::gateClose, -42.0f);
        w.play (0.1);
        const auto [c, at] = findHandle (*w.ed, "Close:");
        if (c != nullptr) for (int i = 0; i < 30; ++i) wheel (*c, at, 0.25f);
        check (near (raw (*w.p, ids::gateClose), -40.0f, 0.01f), "the gate never closes above its opening: " + juce::String (raw (*w.p, ids::gateClose)));
        if (c == nullptr) return;
        // close together, each can still be taken where it is drawn: half way down the lower one begins
        setParam (*w.p, ids::gateClose, -41.0f);
        w.play (0.7);
        int first = 0, second = 0;
        for (float y = 20.0f; y < (float) c->getHeight(); y += 0.25f)
        {
            c->mouseMove (st::testing::mouseEvent (*c, { 800.0f, y }));
            const auto tip = dynamic_cast<juce::TooltipClient&> (*c).getTooltip();
            first += tip.startsWith ("Open:") ? 1 : 0;
            second += tip.startsWith ("Close:") ? 1 : 0;
        }
        check (first > 20 && std::abs (first - second) < 4, "two lines close together share the room between them: " + juce::String (first) + ", " + juce::String (second));
    }

    // the points of the EQ
    {
        Window w (0, (int) style::Module::eq);
        settle();
        auto& p = *w.p;
        const int bell = eqband::bell2, cut = eqband::lowCut;
        SpectrumDisplay* eq = nullptr;
        everyChild<SpectrumDisplay> (*w.ed, [&] (SpectrumDisplay& d) { if (d.isVisible()) eq = &d; });
        if (eq == nullptr) { check (false, "the EQ has a display"); return; }
        auto value = [&] (int b, const char* s) { return raw (p, ids::eq (b, s)); };
        auto ready = [&] (int b)
        {
            for (int i = 0; i < eqband::count; ++i) setParam (p, ids::eq (i, "on"), 1.0f);
            setParam (p, ids::eq (b, "freq"), 1234.5f); setParam (p, ids::eq (b, "gain"), 4.0f); setParam (p, ids::eq (b, "q"), 1.5f);
            clean (p);
            w.play (0.1);
            return findHandle (*w.ed, eqband::name (b) + ":").second.translated (6.0f, 0.0f);
        };
        auto at = ready (bell);
        st::testing::doubleClick (*eq, at);
        check (enter (*eq, nullptr) && near (value (bell, "freq"), 1234.5f, 0.6f) && near (value (bell, "gain"), 4.0f, 0.001f) && steps (p) == 0, "a double-click on a point changes nothing by itself");
        st::testing::doubleClick (*eq, at);
        for (const char* text : { "2 kHz", "-2.5", "Q 3" })
        {
            auto* field = st::testing::openField (*eq);
            check (field != nullptr, juce::String ("a field for ") + text);
            if (field == nullptr) break;
            field->setText (text, false);
            eq->keyPressed (juce::KeyPress (juce::KeyPress::tabKey), field);
            settle (0.02);
        }
        check (near (value (bell, "freq"), 2000.0f, 2.0f) && near (value (bell, "gain"), -2.5f, 0.01f) && near (value (bell, "q"), 3.0f, 0.02f) && steps (p) == 3,
               "Tab goes from the frequency to the gain and to Q: " + juce::String (value (bell, "freq")) + ", " + juce::String (value (bell, "gain")) + ", " + juce::String (value (bell, "q")));
        enter (*eq, nullptr);

        at = ready (bell);
        st::testing::doubleClick (*eq, at);
        drag (*eq, at, { 40.0f, -20.0f }, 0, 3);
        check (st::testing::openField (*eq) == nullptr && value (bell, "freq") > 1300.0f && steps (p) == 1, "the third press on a point drags it, and the field goes");
        at = ready (bell);
        st::testing::click (*eq, at, command);
        check (near (value (bell, "gain"), 0.0f, 0.001f) && near (value (bell, "freq"), 1234.5f, 0.6f) && steps (p) == 1, "Cmd-click resets the gain of a point");
        at = ready (bell);
        eq->mouseDown (st::testing::mouseEvent (*eq, at, 1, alt));
        check (value (bell, "on") > 0.5f, "Alt alone switches nothing yet");
        eq->mouseUp (st::testing::mouseEvent (*eq, at, 1, alt));
        check (value (bell, "on") < 0.5f && steps (p) == 1, "Alt-click switches a band off on release");
        for (auto by : { juce::Point<float> (60.0f, -14.0f), juce::Point<float> (10.0f, -40.0f) })
        {
            at = ready (bell);
            drag (*eq, at, by, alt);
            const bool sideways = by.x > 20.0f, went = std::abs (value (bell, "freq") - 1234.5f) > 20.0f, rose = value (bell, "gain") > 4.5f;
            check (value (bell, "on") > 0.5f && went == sideways && rose != sideways, "an Alt-drag holds to the axis it starts on: " + juce::String (value (bell, "freq")) + ", " + juce::String (value (bell, "gain")));
        }
        at = ready (bell);
        wheel (*eq, at, 0.25f, command);
        wheel (*eq, at, 0.25f, command | shift);
        check (near (value (bell, "gain"), 4.25f, 0.001f) && near (value (bell, "q"), 1.5f, 0.01f), "Cmd and the wheel: the gain, 0.2 dB a notch: " + juce::String (value (bell, "gain")));
        at = ready (cut);
        st::testing::doubleClick (*eq, at);
        check (enter (*eq, "90 Hz") && near (value (cut, "freq"), 90.0f, 0.1f) && value (cut, "on") > 0.5f, "a double-click on a cut types its frequency");
        at = ready (cut);
        st::testing::click (*eq, at, command);
        check (near (value (cut, "freq"), 80.0f, 0.1f), "Cmd-click brings a cut back to its place");
        at = ready (bell);
        drag (*eq, at, { 30.0f, 30.0f }, right);
        check (near (value (bell, "freq"), 1234.5f, 0.6f) && near (value (bell, "gain"), 4.0f, 0.001f), "the right button moves no point");
        w.owned.reset();
    }

    // the field of the lead at its loudest: the voicings stand above the head
    {
        Window w (1);
        settle();
        setParam (*w.p, ids::mainLevel, 6.0f);
        w.play (1.0);
        const auto [c, at] = findHandle (*w.ed, "The lead vocal");
        if (c != nullptr) st::testing::doubleClick (*c, at);
        auto* field = c != nullptr ? st::testing::openField (*c) : nullptr;
        auto* seen = field != nullptr ? w.ed->getContent().getComponentAt (w.ed->getContent().getLocalArea (field, field->getLocalBounds()).getCentre()) : nullptr;
        check (seen != nullptr && (seen == field || field->isParentOf (seen)), "nothing lies over the field of the lead at +6 dB");
        w.owned.reset();
    }

    // the voices on the stage move in two directions: nothing to type
    {
        Window w (1);
        settle();
        auto& p = *w.p;
        const auto level = ids::voice (0, "level"), other = ids::voice (1, "level"), pan = ids::voice (0, "pan");
        const float levelWas = p.param (level).getDefaultValue(), panWas = p.param (pan).getDefaultValue();
        auto ready = [&]
        {
            setParam (p, ids::pairLink (0), 1.0f); setParam (p, ids::voice (0, "on"), 1.0f); setParam (p, ids::voice (1, "on"), 1.0f);
            setParam (p, level, -20.0f); setParam (p, other, -20.0f); setParam (p, pan, -70.0f); setParam (p, ids::voice (1, "pan"), 70.0f);
            clean (p);
            w.play (1.0);
            return findHandle (*w.ed, "Voice 1L:");
        };
        for (int mods : { 0, command, alt })
        {
            const auto [c, at] = ready();
            if (c == nullptr) { check (false, "the first voice is found"); return; }
            if (mods == 0) st::testing::doubleClick (*c, at); else st::testing::click (*c, at, mods);
            check (near (p.param (level).getValue(), levelWas, 1.0e-4f) && near (p.param (pan).getValue(), panWas, 1.0e-4f) && st::testing::openField (*c) == nullptr && steps (p) == 1,
                   juce::String (mods == 0 ? "a double-click" : mods == alt ? "Alt-click" : "Cmd-click") + " resets a voice");
        }
        const auto [c, at] = ready();
        for (int i = 0; i < 5; ++i) wheel (*c, at, 0.25f);
        check (near (raw (p, level), -19.0f, 0.02f) && near (raw (p, other), raw (p, level), 0.001f) && steps (p) == 1, "the wheel over a voice: its level and that of the linked one: " + juce::String (raw (p, level)));
    }

    // lists go along with the fingers, whatever the system says about the direction; switches, and with them all that changes the latency, leave the wheel alone
    for (const bool natural : { false, true })
    {
        const juce::MouseWheelDetails down { 0.0f, -0.3f, natural, true, false };
        auto p = makeProcessor();
        PresetBrowser b (*p);
        const auto size = st::Popover::totalSize (PresetBrowser::panelWidth, PresetBrowser::panelHeight);
        b.setSize (size.x, size.y);
        b.setVisible (true);
        auto* list = b.getComponentAt (size.x - 120, size.y / 2);
        if (list == nullptr) { check (false, "the browser has a list"); break; }
        list->mouseWheelMove (st::testing::mouseEvent (*list, { 60.0f, 10.0f }), down);
        st::testing::click (*list, { 60.0f, 10.0f });
        check (p->presets.getCurrentIndex() == b.getShown()[3], "the list of presets goes down with the wheel: " + juce::String (p->presets.getCurrentIndex()));

        Window w (0, 0);
        w.play (0.5);
        auto* row = findChild<CardRow> (*w.ed);
        auto* card = findChild<ModuleCard> (*w.ed);
        const int x = card->getX();
        row->mouseWheelMove (st::testing::mouseEvent (*row, { 300.0f, 20.0f }), down);
        w.play (1.0);
        check (card->getX() < x - 100, "the row of cards goes on with the wheel: " + juce::String (card->getX() - x));
        int switches = 0;
        auto still = [&] (st::ParameterControl& s)
        {
            const float before = s.getParameter().getValue();
            for (float y : { 0.3f, -0.3f }) s.mouseWheelMove (st::testing::mouseEvent (s, s.getLocalBounds().toFloat().getCentre()), { 0.0f, y, natural, false, false });
            check (juce::exactlyEqual (s.getParameter().getValue(), before), s.getParameter().getName (48) + ": a switch leaves the wheel alone");
            ++switches;
        };
        everyChild<SlideSwitch> (*w.ed, [&] (SlideSwitch& s) { still (s); });
        everyChild<TogglePill> (*w.ed, [&] (TogglePill& s) { still (s); });
        check (switches > 3, juce::String (switches) + " switches");
    }
}

/** The wheel as the system sends it, through the window and with the mouse at rest: every notch reaches what the first one turned. */
static void testWheel()
{
    std::cout << "Editor: the wheel over a mouse at rest\n";
    for (int section = 0; section < 3; ++section)
        for (int module = 0; module < (section == 0 ? (int) style::Module::count : 1); ++module)
        {
            Window w (section, module);
            st::testing::Window screen (w.ed->getWidth(), w.ed->getHeight());
            screen.addAndMakeVisible (*w.ed);
            auto& p = *w.p;
            auto frame = [&] { st::pumpMessages (0.001); w.ed->stepFrame (1.0 / 60.0); };
            for (int i = 0; i < 60; ++i) frame();
            const auto where = "page " + juce::String (section) + "." + juce::String (module);
            int n = 0;
            for (int mods : { 0, (int) juce::ModifierKeys::shiftModifier }) n = st::testing::checkWheel (p, *w.ed, frame, [&] (bool ok, const juce::String& what) { check (ok, where + ", " + what); }, mods);
            check (n > 3, where + ": " + juce::String (n) + " controls take the wheel");

            // the handles of the displays and the stage move away from under the mouse
            if (section == 0) for (auto id : { ids::essLink, ids::eqOn }) setParam (p, id, id == ids::eqOn ? 1.0f : 0.0f);
            for (const auto& h : handles())
            {
                if (h.section != section || (section == 0 && h.module != module)) continue;
                auto& prm = p.param (h.id);
                const float before = prm.getValue(), step = h.down ? -st::feel::wheelStep : st::feel::wheelStep;
                prm.setValueNotifyingHost (prm.convertTo0to1 (h.from));
                juce::Thread::sleep (st::WheelTurn::pauseMs + 20);
                for (int i = 0; i < 40; ++i) frame();
                const auto [c, at] = findHandle (*w.ed, h.tip, h.id == ids::essHigh);
                check (c != nullptr, where + ": " + h.tip + " is found");
                if (c == nullptr) continue;
                std::vector<float> was;
                for (auto* a : p.getParameters()) was.push_back (a->getValue());
                float to = prm.getValue();
                for (int i = 0; i < 40; ++i) to = st::feel::wheelTarget (prm, to, step > 0.0f ? 1.0f : -1.0f);
                st::testing::turnWheel (*c, at, 40, frame);
                int others = 0;
                for (auto* a : p.getParameters()) others += a != &prm && ! juce::approximatelyEqual (a->getValue(), was[(size_t) a->getParameterIndex()]) ? 1 : 0;
                check (std::abs (prm.getValue() - prm.convertTo0to1 (prm.convertFrom0to1 (to))) < 0.002f && others == 0,
                       where + ", 40 notches over \"" + h.tip + "\": " + prm.getCurrentValueAsText() + " of " + prm.getText (to, 32) + ", and " + juce::String (others) + " others");
                prm.setValueNotifyingHost (before);
            }

            if (section != 0 || module != (int) style::Module::eq) { screen.removeChildComponent (w.ed); continue; }
            // the points of the EQ: with Q and the slope they stay where they are, with the gain they don't
            SpectrumDisplay* eq = nullptr;
            everyChild<SpectrumDisplay> (*w.ed, [&] (SpectrumDisplay& d) { if (d.isVisible()) eq = &d; });
            for (int b = 0; b < eqband::count; ++b) setParam (p, ids::eq (b, "on"), 1.0f);
            for (int i = 0; i < 60; ++i) frame();
            auto pointOf = [&] (int band)
            {
                juce::Point<float> sum;
                int found = 0;
                for (float y = 20.0f; y < (float) eq->getHeight(); y += 2.0f)
                    for (float x = 2.0f; x < (float) eq->getWidth(); x += 2.0f)
                    {
                        eq->mouseMove (st::testing::mouseEvent (*eq, { x, y }));
                        if (eq->getTooltip().startsWith (eqband::name (band) + ":")) { sum += { x, y }; ++found; }
                    }
                return found > 0 ? sum / (float) found : juce::Point<float>();
            };
            for (int mods : { 0, (int) juce::ModifierKeys::shiftModifier, (int) juce::ModifierKeys::commandModifier, (int) juce::ModifierKeys::altModifier })
                for (int b = 0; b < eqband::count; ++b)
                {
                    const bool gains = mods == juce::ModifierKeys::commandModifier;
                    auto turnedBy = [gains] (int i) { return ids::eq (i, eqband::isCut (i) ? "slope" : gains ? "gain" : "q"); };
                    for (int i = 0; i < eqband::count; ++i)
                    {
                        if (! eqband::isCut (i)) { setParam (p, ids::eq (i, "gain"), 0.0f); setParam (p, ids::eq (i, "q"), 0.3f); }
                        p.param (turnedBy (i)).setValueNotifyingHost (eqband::isCut (i) ? 0.0f : 0.5f);
                    }
                    juce::Thread::sleep (st::WheelTurn::pauseMs + 20);
                    for (int i = 0; i < 30; ++i) frame();
                    std::vector<float> before;
                    for (auto* prm : p.getParameters()) before.push_back (prm->getValue());
                    st::testing::turnWheel (*eq, pointOf (b), 60, frame, mods);
                    auto& turned = p.param (turnedBy (b));
                    const float to = eqband::isCut (b) ? 1.0f : gains ? 0.75f : 0.5f + 60.0f * st::feel::wheelStep * (mods == juce::ModifierKeys::shiftModifier ? st::feel::wheelFine : 1.0f);
                    int others = 0;
                    for (auto* prm : p.getParameters()) others += prm != &turned && ! juce::approximatelyEqual (prm->getValue(), before[(size_t) prm->getParameterIndex()]) ? 1 : 0;
                    check (std::abs (turned.getValue() - to) < 0.004f && others == 0, "60 notches over the point of " + eqband::name (b) + ": " + juce::String (turned.getValue()) + " of " + juce::String (to) + ", and " + juce::String (others) + " others");
                    const int next = (b + 1) % eqband::count;
                    const float was = p.param (turnedBy (next)).getValue();
                    const auto over = pointOf (next);
                    for (int i = 0; i < 4; ++i) st::testing::turnWheel (*eq, over, 1, frame, mods);
                    check (p.param (turnedBy (next)).getValue() > was && std::abs (turned.getValue() - to) < 0.004f, "over another point, at once: that one (" + eqband::name (next) + ")");
                }
            screen.removeChildComponent (w.ed);
        }
}

/** The window closes while the mouse button is down: the host hears the end of every gesture. */
static void testGone()
{
    std::cout << "Editor: closed in the middle of a drag\n";
    struct Open : juce::AudioProcessorListener
    {
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int) override { ++now; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int) override { --now; }
        int now = 0;
    };
    // the part whose tooltip starts like this; a field if it is null
    auto hold = [] (int section, int module, const char* tip, juce::Point<float> by, const char* what)
    {
        Window w (section, module);
        settle();
        setParam (*w.p, ids::pairLink (0), 1.0f);
        setParam (*w.p, ids::eq (eqband::bell2, "on"), 1.0f);
        w.play (0.5);
        Open open;
        w.p->addListener (&open);
        juce::Component* part = nullptr;
        juce::Point<float> at;
        if (tip == nullptr)
            everyChild<FillSlider> (*w.ed, [&] (FillSlider& f) { if (const auto id = f.getParameter().getParameterID(); part == nullptr && (section == 1 ? id == ids::voice (0, "pan") || id == ids::voice (1, "pan") : id == ids::eqOutput)) { part = &f; at = f.bar().getCentre(); } });
        else
            everyChild<juce::Component> (*w.ed, [&] (juce::Component& c)
            {
                auto* t = dynamic_cast<juce::TooltipClient*> (&c);
                if (part != nullptr || t == nullptr || ! c.isVisible() || (dynamic_cast<DynamicsDisplay*> (&c) == nullptr && dynamic_cast<SpectrumDisplay*> (&c) == nullptr && dynamic_cast<HarmonyStage*> (&c) == nullptr)) return;
                for (float y = 10.0f; y < (float) c.getHeight(); y += 3.0f)
                    for (float x = 4.0f; x < (float) c.getWidth(); x += 4.0f)
                    {
                        c.mouseMove (st::testing::mouseEvent (c, { x, y }));
                        if (t->getTooltip().startsWith (tip)) { part = &c; at = { x, y }; return; }
                    }
            });
        check (part != nullptr, juce::String (what) + " is found");
        if (part == nullptr) return;
        const auto down = st::testing::mouseEvent (*part, at);
        part->mouseDown (down);
        for (float k : { 0.5f, 1.0f }) part->mouseDrag (down.withNewPosition (at + by * k));
        const int held = open.now;
        w.owned.reset();
        check (held > 0 && open.now == 0, juce::String (what) + ": the host hears the end, " + juce::String (open.now) + " of " + juce::String (held) + " gestures stay open");
        w.p->removeListener (&open);
    };
    hold (0, (int) style::Module::eq, nullptr, { 40.0f, 0.0f }, "a field");
    hold (1, 0, nullptr, { 40.0f, 0.0f }, "the pan of a linked voice");
    hold (0, (int) style::Module::eq, (eqband::name (eqband::bell2) + ":").toRawUTF8(), { 20.0f, 20.0f }, "a point of the EQ");
    hold (0, (int) style::Module::saturation, "Low Cut:", { 40.0f, 0.0f }, "the low cut of the saturation");
    hold (0, (int) style::Module::gate, "Open:", { 0.0f, -20.0f }, "a line of the gate");
    hold (0, (int) style::Module::deEsser, "Drag to move", { 20.0f, 0.0f }, "the band of the de-esser");
    hold (1, 0, "Voice", { 20.0f, 20.0f }, "a voice on the stage");

    // the link goes, and comes back, while one of the two is being dragged
    Window w (1);
    settle();
    FillSlider* pan = nullptr;
    everyChild<FillSlider> (*w.ed, [&] (FillSlider& f) { if (const auto id = f.getParameter().getParameterID(); id == ids::voice (0, "pan") || id == ids::voice (1, "pan")) pan = &f; });
    if (pan == nullptr) { check (false, "a harmony has a pan field"); return; }
    std::map<int, int> open;
    struct Each : juce::AudioProcessorListener
    {
        explicit Each (std::map<int, int>& m) : open (m) {}
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails&) override {}
        void audioProcessorParameterChangeGestureBegin (juce::AudioProcessor*, int i) override { ok = ++open[i] == 1 && ok; }
        void audioProcessorParameterChangeGestureEnd (juce::AudioProcessor*, int i) override { ok = --open[i] == 0 && ok; }
        std::map<int, int>& open;
        bool ok = true;
    } each (open);
    for (bool linked : { true, false })
    {
        setParam (*w.p, ids::pairLink (0), linked ? 1.0f : 0.0f);
        w.play (0.1);
        w.p->addListener (&each);
        const auto at = st::testing::mouseEvent (*pan, pan->bar().getCentre());
        pan->mouseDown (at);
        w.p->param (ids::pairLink (0)).setValueNotifyingHost (linked ? 0.0f : 1.0f);
        w.play (0.1);
        pan->mouseDrag (at.withNewPosition (at.position.translated (30.0f, 0.0f)));
        pan->mouseUp (at.withNewPosition (at.position.translated (30.0f, 0.0f)));
        w.p->removeListener (&each);
        for (auto& [index, count] : open) check (count == 0, "the link changes during a drag: " + w.p->getParameters()[index]->getName (64) + " " + juce::String (count));
        check (each.ok, "the link changes during a drag: every gesture begins and ends once");
        each.ok = true;
        open.clear();
    }
}

/** What one frame of the whole window costs at 2x while audio runs (the worst case: a host repaints only what changed). */
static void testFrameTime()
{
    static const char* const names[] = { "Correction", "Harmonies", "Effects" };
    for (int section = 0; section < 3; ++section)
    {
        Window w (section);
        w.play (3.0);
        w.paint();
        std::vector<double> whole, tick;
        for (int i = 0; i < 360; ++i)
        {
            w.audio();
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            w.ed->stepFrame (1.0 / 60.0);
            const auto t1 = juce::Time::getMillisecondCounterHiRes();
            w.paint();
            whole.push_back (juce::Time::getMillisecondCounterHiRes() - t0);
            tick.push_back (t1 - t0);
        }
        std::sort (whole.begin(), whole.end());
        std::sort (tick.begin(), tick.end());
        auto at = [] (const std::vector<double>& v, double part) { return v[(size_t) (part * (double) (v.size() - 1))]; };
        juce::String load;
       #if ! JUCE_WINDOWS
        double now[1] = {};
        if (getloadavg (now, 1) == 1) load = ", machine load " + juce::String (now[0], 1);
       #endif
        std::cout << "  " << juce::String (names[section]).paddedRight (' ', 11) << " whole window at 2x: median " << juce::String (at (whole, 0.5), 2) << " ms, 95 % " << juce::String (at (whole, 0.95), 2)
                  << " ms, of which the update " << juce::String (at (tick, 0.5), 2) << " ms" << load << "\n";
        check (at (whole, 0.5) < 10.0 * paintTimeSlack(), juce::String (names[section]) + ": a frame takes " + juce::String (at (whole, 0.5), 2) + " ms");
    }
}

/** A component's class, readable. */
static juce::String typeName (const juce::Component& c)
{
   #if JUCE_WINDOWS
    juce::String n (typeid (c).name());
    if (n.containsChar (' ')) n = n.fromFirstOccurrenceOf (" ", false, false);
   #else
    int status = 0;
    char* d = abi::__cxa_demangle (typeid (c).name(), nullptr, nullptr, &status);
    juce::String n (d != nullptr ? d : typeid (c).name());
    std::free (d);
   #endif
    n = n.replace ("stvox::", "").replace ("(anonymous namespace)::", "").replace ("`anonymous namespace'::", "");
    if (c.getName().isNotEmpty()) n << " '" << c.getName() << "'";
    return n;
}

/** --paint-profile: where a frame's time goes on this machine. What single drawing operations cost, the whole window
    painted the way the "editor" test does, and every component painted alone at 2x (with the frame's update first). */
static void paintProfile()
{
    auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
    auto median = [] (std::vector<double> v) { std::sort (v.begin(), v.end()); return v[v.size() / 2]; };
    // Direct2D (Windows) draws later, on its own: reading back a picture of one pixel waits until everything drawn before it is
    // done. Every time below includes that wait, so it holds what the graphics card does too (a no-op on a Mac).
    juce::Image syncPixel (juce::Image::ARGB, 1, 1, true);
    auto finish = [&] { juce::Graphics g (syncPixel); g.fillAll (juce::Colours::black); };

    std::cout << "Drawing operations at 2x, each 20 times in one picture of 1100 x 300 (ms per operation, context excluded)\n";
    {
        juce::Image img (juce::Image::ARGB, 2200, 600, true);
        img.setBackupEnabled (false);
        const auto box = juce::Rectangle<float> (20.0f, 20.0f, 600.0f, 200.0f);
        juce::Path wave, rounded, smallRound;
        for (int i = 0; i <= 600; ++i)
        {
            const juce::Point<float> p (20.0f + (float) i, 120.0f + 60.0f * std::sin ((float) i * 0.05f));
            if (i == 0) wave.startNewSubPath (p); else wave.lineTo (p);
        }
        juce::Path filled (wave);
        filled.lineTo (620.0f, 220.0f); filled.lineTo (20.0f, 220.0f); filled.closeSubPath();
        rounded.addRoundedRectangle (box, 9.6f);
        smallRound.addRoundedRectangle (juce::Rectangle<float> (20.0f, 20.0f, 120.0f, 60.0f), 9.6f);
        juce::Image picture (juce::Image::ARGB, 1200, 400, true);
        { juce::Graphics g (picture); g.setGradientFill (juce::ColourGradient (juce::Colours::red, 0, 0, juce::Colours::blue.withAlpha (0.3f), 0, 400, false)); g.fillAll(); }
        juce::Image software (juce::SoftwareImageType().create (juce::Image::ARGB, 1200, 400, true));
        { juce::Graphics g (software); g.fillAll (juce::Colours::green.withAlpha (0.5f)); }
        const auto font = st::fonts::semibold (11.2f);
        struct Op { const char* name; std::function<void (juce::Graphics&)> draw; };
        const std::vector<Op> ops = {
            { "fill rect 600x200", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRect (box); } },
            { "fill rounded rect 600x200", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRoundedRectangle (box, 9.6f); } },
            { "draw rounded rect outline", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white.withAlpha (0.2f)); g.drawRoundedRectangle (box, 9.6f, 0.85f); } },
            { "small rounded rect 120x60", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRoundedRectangle ({ 20.0f, 20.0f, 120.0f, 60.0f }, 9.6f); } },
            { "linear gradient rounded rect", [&] (juce::Graphics& g) { g.setGradientFill (juce::ColourGradient (juce::Colours::white, 0, 20, juce::Colours::black, 0, 220, false)); g.fillRoundedRectangle (box, 9.6f); } },
            { "radial gradient ellipse", [&] (juce::Graphics& g) { g.setGradientFill (juce::ColourGradient (juce::Colours::white, 320, 120, juce::Colours::transparentBlack, 620, 120, true)); g.fillEllipse (box); } },
            { "stroke 600-point path 1.5", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white); g.strokePath (wave, juce::PathStrokeType (1.5f)); } },
            { "fill 600-point path", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white.withAlpha (0.3f)); g.fillPath (filled); } },
            { "fill 600-point path, gradient", [&] (juce::Graphics& g) { g.setGradientFill (juce::ColourGradient (juce::Colours::white, 0, 20, juce::Colours::transparentWhite, 0, 220, false)); g.fillPath (filled); } },
            { "text, 12 characters", [&] (juce::Graphics& g) { g.setColour (juce::Colours::white); g.setFont (font); g.drawText ("Formant 0.0%", box, juce::Justification::centred, false); } },
            { "image 600x200 at 2x (native)", [&] (juce::Graphics& g) { g.drawImage (picture, box); } },
            { "image 600x200 transformed", [&] (juce::Graphics& g) { g.drawImageTransformed (picture, juce::AffineTransform::scale (0.5f).translated (20.0f, 20.0f)); } },
            { "image 600x200 with opacity 0.5", [&] (juce::Graphics& g) { g.setOpacity (0.5f); g.drawImage (picture, box); } },
            { "image 600x200 (software image)", [&] (juce::Graphics& g) { g.drawImage (software, box); } },
            { "clip to rounded path, fill", [&] (juce::Graphics& g) { juce::Graphics::ScopedSaveState s (g); g.reduceClipRegion (rounded); g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRect (box); } },
            { "clip to small rounded path, fill", [&] (juce::Graphics& g) { juce::Graphics::ScopedSaveState s (g); g.reduceClipRegion (smallRound); g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRect (box); } },
            { "clip to rect, fill", [&] (juce::Graphics& g) { juce::Graphics::ScopedSaveState s (g); g.reduceClipRegion (box.reduced (10.0f).getSmallestIntegerContainer()); g.setColour (juce::Colours::white.withAlpha (0.2f)); g.fillRect (box); } },
            { "transparency layer, fill", [&] (juce::Graphics& g) { juce::Graphics::ScopedSaveState s (g); g.reduceClipRegion (box.getSmallestIntegerContainer()); g.beginTransparencyLayer (0.5f); g.setColour (juce::Colours::white); g.fillRect (box); g.endTransparencyLayer(); } },
            { "save/restore state only", [&] (juce::Graphics& g) { juce::Graphics::ScopedSaveState s (g); g.addTransform (juce::AffineTransform::translation (0.5f, 0.0f)); } },
        };
        auto timeOp = [&] (const std::function<void (juce::Graphics&)>& draw, int times)
        {
            std::vector<double> t;
            for (int i = 0; i < 25; ++i)
            {
                const auto t0 = now();
                {
                    juce::Graphics g (img);
                    g.addTransform (juce::AffineTransform::scale (2.0f));
                    for (int k = 0; k < times; ++k) draw (g);
                }
                finish();
                t.push_back (now() - t0);
            }
            return median (t);
        };
        const double empty = timeOp ([] (juce::Graphics&) {}, 1);
        std::cout << "  " << juce::String ("an empty context").paddedRight (' ', 36) << juce::String (empty, 3) << " ms\n";
        {
            juce::Image tiny (juce::Image::ARGB, 256, 168, true);
            tiny.setBackupEnabled (false);
            std::vector<double> t;
            for (int i = 0; i < 25; ++i) { const auto t0 = now(); { juce::Graphics g (tiny); g.fillAll (juce::Colours::red); } t.push_back (now() - t0); }
            std::cout << "  " << juce::String ("a context on 256 x 168, one fill").paddedRight (' ', 36) << juce::String (median (t), 3) << " ms\n";
            t.clear();
            tiny.setBackupEnabled (true);
            for (int i = 0; i < 25; ++i) { const auto t0 = now(); { juce::Graphics g (tiny); g.fillAll (juce::Colours::red); } t.push_back (now() - t0); }
            std::cout << "  " << juce::String ("the same, read back").paddedRight (' ', 36) << juce::String (median (t), 3) << " ms\n";
            t.clear();
            for (int i = 0; i < 25; ++i)
            {
                const auto t0 = now();
                { juce::Graphics g (tiny); g.fillAll (juce::Colours::red); }
                { juce::Graphics g (img); g.addTransform (juce::AffineTransform::scale (2.0f)); g.drawImage (tiny, { 0.0f, 0.0f, 128.0f, 84.0f }); }
                t.push_back (now() - t0);
            }
            std::cout << "  " << juce::String ("small picture redrawn, then drawn").paddedRight (' ', 36) << juce::String (median (t) - empty, 3) << " ms\n";
        }
        for (auto& op : ops)
            std::cout << "  " << juce::String (op.name).paddedRight (' ', 36) << juce::String ((timeOp (op.draw, 20) - empty) / 20.0, 3) << " ms\n";
    }

    static const char* const names[] = { "Correction", "Harmonies", "Effects" };
    for (int section = 0; section < 3; ++section)
    {
        Window w (section);
        w.play (3.0);
        w.paint();
        auto frames = [&] (bool update, bool backup, juce::Image::PixelFormat format, bool wait)
        {
            const auto kept = w.image;
            w.image = juce::Image (format, kept.getWidth(), kept.getHeight(), true);
            w.image.setBackupEnabled (backup);
            w.paint();
            std::vector<double> t;
            for (int i = 0; i < 60; ++i)
            {
                w.audio();
                if (update) w.ed->stepFrame (1.0 / 60.0);
                const auto t0 = now();
                w.paint();
                if (wait) finish();
                t.push_back (now() - t0);
            }
            w.image = kept;
            return median (t);
        };
        std::cout << "\n" << names[section] << ": whole window at 2x, paint only. ARGB picture read back (the test): " << juce::String (frames (true, true, juce::Image::ARGB, false), 2)
                  << " ms; RGB read back: " << juce::String (frames (true, true, juce::Image::RGB, false), 2)
                  << " ms; not read back, drawing finished: " << juce::String (frames (true, false, juce::Image::ARGB, true), 2)
                  << " ms; nothing changed: " << juce::String (frames (false, false, juce::Image::ARGB, true), 2)
                  << " ms; not read back, not waited for: " << juce::String (frames (true, false, juce::Image::ARGB, false), 2) << " ms\n";
        {
            // what copying a window's picture into RGB costs on the processor alone
            juce::Image from (juce::SoftwareImageType().create (juce::Image::ARGB, w.image.getWidth(), w.image.getHeight(), true));
            juce::Image to (juce::SoftwareImageType().create (juce::Image::RGB, w.image.getWidth(), w.image.getHeight(), true));
            std::vector<double> t;
            for (int i = 0; i < 10; ++i)
            {
                const auto t0 = now();
                juce::Image::BitmapData out (to, juce::Image::BitmapData::writeOnly);
                out.convertFrom (juce::Image::BitmapData (from, juce::Image::BitmapData::readOnly));
                t.push_back (now() - t0);
            }
            std::cout << "  converting the picture from ARGB to RGB in memory: " << juce::String (median (t), 2) << " ms\n";
        }

        double baseline = 0.0;
        {
            juce::Image img (juce::Image::ARGB, 256, 168, true);
            img.setBackupEnabled (false);
            std::vector<double> t;
            for (int i = 0; i < 25; ++i) { const auto t0 = now(); { juce::Graphics g (img); } finish(); t.push_back (now() - t0); }
            baseline = median (t);
        }
        struct Row { juce::String name; int depth; double total, self, drawn; float alpha; bool cached, inCache; juce::Rectangle<int> bounds; };
        std::vector<Row> rows;
        std::function<double (juce::Component&, int, bool)> visit = [&] (juce::Component& c, int depth, bool inCache) -> double
        {
            if ((depth > 0 && ! c.isVisible()) || c.getWidth() <= 0 || c.getHeight() <= 0) return 0.0;
            juce::Image img (juce::Image::ARGB, 2 * c.getWidth(), 2 * c.getHeight(), true);
            img.setBackupEnabled (false);
            auto* cache = c.getCachedComponentImage();
            auto time = [&] (bool viaCache)
            {
                std::vector<double> t;
                for (int i = 0; i < 12; ++i)
                {
                    w.audio();
                    w.ed->stepFrame (1.0 / 60.0);
                    const auto t0 = now();
                    {
                        juce::Graphics g (img);
                        g.addTransform (juce::AffineTransform::scale (2.0f));
                        if (viaCache) cache->paint (g);         // as its parent paints it: from the picture, drawn again only when invalid
                        else c.paintEntireComponent (g, true);
                    }
                    finish();
                    t.push_back (now() - t0 - baseline);
                }
                return median (t);
            };
            const double drawn = time (false), total = cache != nullptr ? time (true) : drawn;
            const auto index = rows.size();
            rows.push_back ({ typeName (c), depth, total, 0.0, drawn, c.getAlpha(), cache != nullptr, inCache, c.getBoundsInParent() });
            double children = 0.0;
            for (auto* child : juce::Array<juce::Component*> (c.getChildren()))
            {
                const double k = visit (*child, depth + 1, inCache || cache != nullptr);
                if (cache == nullptr) children += k;
            }
            rows[index].self = total - children;
            return total;
        };
        visit (*w.ed, 0, false);
        std::cout << "  components alone (total = with children, self = total minus children; drawing finished, an empty context taken off; cached: from its picture, drawn = painting it anew)\n";
        for (auto& r : rows)
            if (r.total >= 0.4 || r.self >= 0.25 || (r.cached && r.drawn >= 0.4))
                std::cout << "  " << juce::String().paddedRight (' ', 2 * r.depth) << r.name << "  [" << r.bounds.toString() << (r.alpha < 1.0f ? ", alpha " + juce::String (r.alpha, 2) : juce::String())
                          << (r.cached ? ", cached, drawn " + juce::String (r.drawn, 2) : juce::String()) << (r.inCache ? ", in a picture" : "") << "]  total " << juce::String (r.total, 2) << ", self " << juce::String (r.self, 2) << "\n";
        std::vector<Row> bySelf;
        for (auto& r : rows) if (! r.inCache) bySelf.push_back (r);
        std::sort (bySelf.begin(), bySelf.end(), [] (const Row& a, const Row& b) { return a.self > b.self; });
        std::cout << "  most self time (outside pictures):\n";
        for (size_t i = 0; i < std::min<size_t> (15, bySelf.size()); ++i)
            std::cout << "    " << juce::String (bySelf[i].self, 2).paddedLeft (' ', 6) << " ms  " << bySelf[i].name << " [" << bySelf[i].bounds.toString() << "]\n";
        std::cout << "  " << rows.size() << " components\n";
    }
}

/** A window that opens does not show a peak from before. */
static void testHeldPeak()
{
    Window w (0);
    juce::AudioBuffer<float> loud (2, 400);
    for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::fill (loud.getWritePointer (c), 2.0f, 400);
    juce::MidiBuffer midi;
    w.p->processBlock (loud, midi);
    w.ed->stepFrame (1.0 / 60.0);
    auto held = [&] { float most = -100.0f; everyChild<UprightMeter> (*w.ed, [&] (UprightMeter& m) { most = juce::jmax (most, m.getHeldPeak()); }); return most; };
    check (held() < -60.0f, "an opening window shows an old peak: " + juce::String (held(), 1) + " dB");
    for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::fill (loud.getWritePointer (c), 2.0f, 400);
    w.p->processBlock (loud, midi);
    w.ed->stepFrame (1.0 / 60.0);
    check (held() > 0.0f, "a peak over 0 dB is not held");
}

static void testEditor()
{
    std::cout << "Editor: gestures, popovers, text, time per frame\n";
    juce::PropertySet stars;
    Favorites::testStore = &stars;
    testGestures();
    testPopovers();
    testStripText();
    testCard();
    testHeldPeak();
    testFrameTime();
    Favorites::testStore = nullptr;
}

static void testCpu()
{
    std::cout << "CPU (one core, 512-sample blocks)\n";
    for (double sr : { 48000.0, 96000.0 })
        for (int full = 0; full < 2; ++full)
        {
            auto p = makeProcessor (sr);
            if (full)
            {
                for (auto& id : { ids::tuneOn, ids::reverbOn, ids::delayOn, ids::modOn, ids::doublerOn }) setParam (*p, id, 1.0f);
                setParam (*p, ids::essAmount, 50.0f); setParam (*p, ids::optoAmount, 50.0f); setParam (*p, ids::satMix, 50.0f); setParam (*p, ids::shapeDynamic, 50.0f);
                setParam (*p, ids::gateOpen, -50.0f); setParam (*p, ids::shapeTilt, 2.0f);
                for (int b = 1; b < 7; ++b) setParam (*p, ids::eq (b, "gain"), 3.0f);
                for (int v = 0; v < limits::numVoices; ++v) setParam (*p, ids::voice (v, "on"), 1.0f);
                for (int v = 0; v < limits::numVoices; ++v) setParam (*p, ids::voice (v, "formant"), 1.0f);
            }
            const auto in = TestVoice::phrase (sr, { 57, 60, 64, 62, 57, 60, 64, 62 }, 1.0, 10.0, 20.0, true);
            const auto start = juce::Time::getMillisecondCounterHiRes();
            run (*p, in);
            const double ms = juce::Time::getMillisecondCounterHiRes() - start;
            std::cout << "  " << sr << (full ? " Hz, everything on: " : " Hz, Init: ") << juce::String (100.0 * ms / (1000.0 * in.getNumSamples() / sr), 2) << " %\n";
        }
}

static void writeWav (const juce::String& path, const juce::AudioBuffer<float>& audio, double sr)
{
    auto file = juce::File::getCurrentWorkingDirectory().getChildFile (path);
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    if (auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (2).withBitsPerSample (24)))
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    std::cout << "wrote " << file.getFullPathName() << "\n";
}

static void renderFile (const juce::StringArray& args)
{
    const int at = args.indexOf ("--render");
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File::getCurrentWorkingDirectory().getChildFile (args[at + 1])));
    if (reader == nullptr) { std::cout << "can't read " << args[at + 1] << "\n"; return; }
    juce::AudioBuffer<float> in (2, (int) reader->lengthInSamples);
    reader->read (&in, 0, in.getNumSamples(), 0, true, true);
    auto p = makeProcessor (reader->sampleRate);
    for (int i = at + 3; i < args.size(); ++i)
        if (args[i].containsChar ('=')) setParam (*p, args[i].upToFirstOccurrenceOf ("=", false, false), args[i].fromFirstOccurrenceOf ("=", false, false).getFloatValue());
    p->prepareToPlay (reader->sampleRate, 512);
    writeWav (args[at + 2], run (*p, in), reader->sampleRate);
}

int main (int argc, char** argv)
{
    juce::StringArray args (argv + 1, argc - 1);
    if (args.contains ("--load"))
    {
        // processor time while it plays, as a DAW's meter shows it (options: st_load.h)
        juce::ScopedJuceInitialiser_GUI gui;
        StVoxProcessor p;
        // every page somebody leaves open; `--page <name>` measures one of them silent as well
        std::vector<std::pair<juce::String, std::function<void()>>> pages;
        const char* const names[] = { "tune", "gate", "shape", "de-esser", "eq", "compressor", "saturation" };
        for (int m = 0; m < (int) std::size (names); ++m)
            pages.push_back ({ names[m], [&p, m] { p.uiState.setProperty ("section", 0, nullptr); p.uiState.setProperty ("module", m, nullptr); } });
        pages.push_back ({ "harmonies", [&p] { p.uiState.setProperty ("section", 1, nullptr); } });
        pages.push_back ({ "effects", [&p] { p.uiState.setProperty ("section", 2, nullptr); } });
        const auto page = args.contains ("--page") ? args[args.indexOf ("--page") + 1] : juce::String();
        for (auto& [name, open] : pages) if (name == page) open();
        if (args.contains ("--scale-open"))       // with the scale's popover open
        {
            p.setPlayConfigDetails (2, 2, 48000.0, 512);
            p.prepareToPlay (48000.0, 512);
            st::LoadTest load (p);
            load.prepareEditor = [] (juce::AudioProcessorEditor& e) { if (auto* editor = dynamic_cast<StVoxEditor*> (&e)) editor->openScaleEditor(); };
            load.run ("scale open, playing", true, true);
            load.run ("scale open, silent", true, false);
            load.close();
            return 0;
        }
        return st::runLoadTool (p, args, page.isEmpty() ? pages : decltype (pages)());
    }
    if (args.contains ("--snapshot")) return runSnapshots (argc, argv);
    juce::ScopedJuceInitialiser_GUI gui;
    if (args.contains ("--state-compat")) { args.removeString ("--state-compat"); return runStateCompat (args) == 0 ? 0 : 1; }
    if (args.contains ("--render")) { renderFile (args); return 0; }
    if (args.contains ("--bench")) { args.removeString ("--bench"); return pitchbench::run (args); }
    if (args.contains ("--sing")) { args.removeString ("--sing"); return pitchbench::writeScenario (args); }
    if (args.contains ("--marks")) { args.removeString ("--marks"); return pitchbench::writeMarks (args); }
    if (args.contains ("--clips")) { args.removeString ("--clips"); return pitchbench::followClips (args); }
    if (args.contains ("--raster-cost")) { printRasterCost(); return 0; }
    if (args.contains ("--paint-profile"))
    {
        juce::PropertySet stars;
        Favorites::testStore = &stars;
        paintProfile();
        return 0;
    }
    if (args.contains ("--pitch"))
    {
        // --pitch: the tracked pitch of the test phrase, one line per 8 ms
        const double sr = 48000.0;
        const auto in = TestVoice::phrase (sr, { 57, 60, 67, 64, 62, 57, 0, 55 }, 0.42, 28.0, 38.0, true);
        auto p = makeProcessor (sr);
        setParam (*p, ids::tuneOn, 1.0f);
        setParam (*p, ids::tuneSpeed, 62.0f);
        setParam (*p, ids::scale, 2.0f);
        setParam (*p, ids::root, 9.0f);
        run (*p, in);
        auto& h = p->getEngine().tune.history;
        for (uint32_t i = 0; i < h.getWritten(); ++i)
        {
            const auto f = h.read (i);
            std::cout << juce::String ((double) i / h.getFrameRate(), 3) << "  in " << juce::String (f.inDb, 2) << "  out " << juce::String (f.outDb, 2) << "  target " << f.detDb << "\n";
        }
        return 0;
    }
    if (args.contains ("--voice"))
    {
        std::vector<double> notes;
        for (int n : { 57, 59, 60, 64, 62, 57, 52, 55, 57, 60, 67, 64, 0, 62, 60, 57 }) notes.push_back (n);
        writeWav (args[args.indexOf ("--voice") + 1], TestVoice::phrase (48000.0, notes, 0.45, 20.0, 30.0, true), 48000.0);
        return 0;
    }

    auto wanted = [&] (const char* name) { return args.isEmpty() || args.contains (name); };
    if (wanted ("transparency")) testTransparency();
    if (wanted ("tune")) testTune();
    if (wanted ("tracking")) testTracking();
    if (wanted ("octaves")) testOctaves();
    if (wanted ("harmonies")) testHarmonies();
    if (wanted ("singer")) testSinger();
    if (wanted ("key")) testKey();
    if (wanted ("gate")) testGate();
    if (wanted ("shape")) testShape();
    if (wanted ("deesser")) testDeEsser();
    if (wanted ("eq")) testEq();
    if (wanted ("compressor")) { testCompressor(); testCompressorDetails(); }
    if (wanted ("order")) testOrder();
    if (wanted ("stereo")) testStereo();
    if (wanted ("saturation")) testSaturation();
    if (wanted ("effects")) testEffects();
    if (wanted ("doubler")) testDoubler();
    if (wanted ("limiter")) testLimiter();
    if (wanted ("stress")) testStress();
    if (wanted ("session")) testSession();
    if (wanted ("presets")) testPresets();
    if (wanted ("browser")) testBrowser();
    if (wanted ("raster")) testRaster (check);
    if (wanted ("window")) testWindow (check);
    if (wanted ("ui")) testUi();
    if (wanted ("feel")) testFeel();
    if (wanted ("handles")) testHandles();
    if (wanted ("wheel")) testWheel();
    if (wanted ("gone")) testGone();
    if (wanted ("editor")) testEditor();
    if (wanted ("cpu")) testCpu();
    if (wanted ("state-compat")) failures += runStateCompat ({});

    std::cout << (failures == 0 ? "ALL PASSED\n" : juce::String (failures) + " FAILED\n");
    return failures == 0 ? 0 : 1;
}
