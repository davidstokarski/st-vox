#pragma once
#include <juce_dsp/juce_dsp.h>
#include <functional>

/** A singer with everything that makes real voices hard to follow: glides, scoops, uneven pulses, creak, breath, vowels that
    move, voiced and unvoiced consonants, a room. The true pitch and the phase of the glottis are known at every sample, and
    the same performance can be sung at another pitch: the ideal result of a transposition. Seeded and deterministic. */
class Singer
{
public:
    /** What the singer does at a moment. */
    struct Moment
    {
        double note = 0.0;        // MIDI note
        double voice = 1.0;       // amount of voice, 0..1
        double breath = 0.05;     // noise through the vocal tract
        double hiss = 0.0;        // sibilance, past the vocal tract
        double vowel = 0.0;       // 0 "ah", 1 "ee", 2 "oh", in between: a glide
        double aim = 0.0;         // the note the singer means (0 = none in particular)
    };
    struct Flaws
    {
        double jitter = 0.003, shimmer = 0.03;     // from pulse to pulse
        double creak = 0.0;                        // every other pulse weaker, 0..1
        double room = 0.0;                         // level of a short reverb
        double noise = 0.0;                        // background, linear
        double level = 0.4;                        // peak
    };
    struct Take
    {
        std::vector<float> audio;
        std::vector<double> phase, note, aim;      // cycles since the start; the note sung (0 = no voice) and the one meant
    };

    static Take sing (double sr, double seconds, const std::function<Moment (double)>& score, const Flaws& flaws, double shift = 0.0, int seed = 11)
    {
        juce::Random pulses (seed), noise (seed + 1), hum (seed + 2);
        const int n = (int) (seconds * sr);
        Take t;
        t.audio.resize ((size_t) n);
        t.phase.resize ((size_t) n);
        t.note.resize ((size_t) n);
        t.aim.resize ((size_t) n);
        constexpr double pi = juce::MathConstants<double>::pi;
        static constexpr double f[3][5] = { { 700, 1220, 2600, 3400, 4900 }, { 300, 2250, 3000, 3700, 5200 }, { 480, 820, 2500, 3300, 4700 } };
        static constexpr double b[5] = { 90, 110, 170, 250, 500 }, g[5] = { 1.0, 0.6, 0.45, 0.4, 0.5 };
        double z1[5] {}, z2[5] {}, a1[5] {}, a2[5] {}, phase = 0.0, last = 0.0, rate = 1.0, strength = 1.0, lp = 0.0, lp2 = 0.0;
        int64_t cycle = 0;
        constexpr int over = 4;                    // the pulses are made at four times the rate
        for (int i = 0; i < n; ++i)
        {
            const Moment m = score (i / sr);
            const double sung = m.note + shift;
            const double hz = 440.0 * std::exp2 ((sung - 69.0) / 12.0);
            if (i % 16 == 0)
            {
                // the tract belongs to the performance, not to the transposition
                const double own = 440.0 * std::exp2 ((m.note - 69.0) / 12.0);
                const int v = juce::jlimit (0, 1, (int) m.vowel);
                const double x = juce::jlimit (0.0, 1.0, m.vowel - v);
                for (int k = 0; k < 5; ++k)
                {
                    double at = f[v][k] * std::pow (f[v + 1][k] / f[v][k], x);
                    if (k == 0) at = juce::jmax (at, own * 1.02);
                    const double r = std::exp (-pi * b[k] / sr);
                    a1[k] = 2.0 * r * std::cos (2.0 * pi * at / sr);
                    a2[k] = -r * r;
                }
            }
            double x = 0.0;
            for (int o = 0; o < over; ++o)
            {
                phase += hz * rate / (sr * over);
                if (phase >= 1.0)
                {
                    phase -= 1.0;
                    ++cycle;
                    rate = 1.0 + flaws.jitter * (pulses.nextDouble() * 2.0 - 1.0);
                    strength = (1.0 + flaws.shimmer * (pulses.nextDouble() * 2.0 - 1.0)) * ((cycle & 1) ? 1.0 - flaws.creak : 1.0);
                }
                const double open = 0.42, close = 0.6;
                const double flow = phase < open ? 0.5 - 0.5 * std::cos (pi * phase / open) : phase < close ? std::cos (0.5 * pi * (phase - open) / (close - open)) : 0.0;
                x += (flow * strength - last);
                last = flow * strength;
            }
            x *= sr / 48000.0 * m.voice * 6.0 * (150.0 / juce::jmax (80.0, hz));
            const double w = noise.nextDouble() * 2.0 - 1.0;
            x += w * m.breath * 0.05;
            double y = 3.0 * x;
            for (int k = 0; k < 5; ++k)
            {
                const double v = x + a1[k] * z1[k] + a2[k] * z2[k];
                z2[k] = z1[k];
                z1[k] = v;
                y += g[k] * v * (k & 1 ? -1.0 : 1.0);
            }
            lp += (1.0 - std::exp (-2.0 * pi * 5000.0 / sr)) * (w - lp);
            lp2 += (1.0 - std::exp (-2.0 * pi * 9000.0 / sr)) * (w - lp - lp2);
            t.audio[(size_t) i] = (float) (y * 0.045 + 0.12 * m.hiss * lp2);
            t.phase[(size_t) i] = (double) cycle + phase;
            t.note[(size_t) i] = m.voice > 0.12 ? sung : 0.0;
            t.aim[(size_t) i] = m.voice > 0.12 && m.aim > 0.0 ? m.aim + shift : 0.0;
        }
        if (flaws.room > 0.0)
        {
            // a few early reflections into three combs
            const auto dry = t.audio;
            for (auto [ms, feedback] : { std::pair<double, double> { 29.7, 0.72 }, { 37.1, 0.69 }, { 43.3, 0.66 } })
            {
                const auto d = (size_t) (ms * 0.001 * sr);
                std::vector<float> comb (dry.size(), 0.0f);
                for (size_t i = d; i < dry.size(); ++i) { comb[i] = dry[i - d] + (float) feedback * comb[i - d]; t.audio[i] += (float) (flaws.room * 0.33) * comb[i]; }
            }
        }
        float top = 1.0e-9f;
        for (float s : t.audio) top = juce::jmax (top, std::abs (s));
        for (float& s : t.audio) s = s / top * (float) flaws.level + (float) (flaws.noise * (hum.nextDouble() * 2.0 - 1.0));
        return t;
    }

    //==============================================================================
    struct Scenario { juce::String name; double seconds; std::function<Moment (double)> score; Flaws flaws; };

    static double smooth (double x) { x = juce::jlimit (0.0, 1.0, x); return x * x * (3.0 - 2.0 * x); }

    /** Notes of `each` seconds with a glide into each, a rest at the end of the phrase. */
    static std::function<Moment (double)> melody (std::vector<double> notes, double each, double glide, double vibrato = 0.0, double breath = 0.05, double off = 0.0)
    {
        return [=] (double t)
        {
            Moment m;
            const int count = (int) notes.size(), k = juce::jlimit (0, count - 1, (int) (t / each));
            const double local = t - k * each;
            const double from = notes[(size_t) juce::jmax (0, k - 1)], to = notes[(size_t) k];
            m.note = from + (to - from) * smooth (local / glide) + off;
            m.aim = local < 0.5 * glide ? from : to;
            m.note += 0.01 * vibrato * std::sin (juce::MathConstants<double>::twoPi * 5.7 * t) * smooth ((local - glide) / 0.15);
            m.voice = smooth (t / 0.03) * smooth ((count * each - t) / 0.05);
            m.breath = breath * m.voice;
            m.vowel = juce::jmax (0, k - 1) % 3 + (k % 3 - juce::jmax (0, k - 1) % 3) * smooth (local / 0.06);     // the mouth takes a moment too
            return m;
        };
    }

    static std::vector<Scenario> scenarios (double base)
    {
        const std::vector<double> tune { base, base + 2, base + 4, base + 7, base + 5, base + 4, base - 1, base };
        std::vector<Scenario> s;
        Flaws plain;
        s.push_back ({ "legato", 4.0, melody (tune, 0.5, 0.08), plain });
        s.push_back ({ "vibrato", 4.0, melody ({ base, base + 4, base + 2 }, 1.33, 0.08, 80.0), plain });
        s.push_back ({ "sloppy", 4.0, melody (tune, 0.5, 0.12, 60.0, 0.05, 0.3), plain });       // 30 ct sharp with a wide vibrato
        s.push_back ({ "trill", 3.8, melody ({ base, base + 2, base, base + 2, base, base + 2, base, base + 2, base, base + 2, base + 4, base + 2, base + 4, base + 2, base + 4, base + 2, base + 4, base + 5, base + 4, base + 5 }, 0.19, 0.04), plain });   // two notes in turn, slower than any vibrato
        s.push_back ({ "runs", 2.4, melody ({ base, base + 2, base + 4, base + 5, base + 7, base + 5, base + 4, base + 2, base, base + 2, base + 4, base + 5, base + 7, base + 9, base + 11, base + 12, base + 11, base + 9, base + 7, base + 5, base + 4, base + 2, base, base }, 0.1, 0.03), plain });
        { Flaws f; f.jitter = 0.015; f.shimmer = 0.18; s.push_back ({ "rough", 4.0, melody (tune, 0.5, 0.06, 20.0), f }); }
        { Flaws f; f.jitter = 0.006; f.shimmer = 0.08; s.push_back ({ "breathy", 4.0, melody (tune, 0.5, 0.08, 20.0, 1.0), f }); }
        { Flaws f; f.creak = 0.3; f.jitter = 0.01; f.shimmer = 0.08; s.push_back ({ "creak", 4.0, melody (tune, 0.5, 0.08), f }); }
        { Flaws f; f.room = 0.35; f.noise = 0.002; s.push_back ({ "room", 4.0, melody (tune, 0.5, 0.08, 25.0), f }); }
        { Flaws f; f.level = 0.006; f.noise = 0.00004; s.push_back ({ "quiet", 4.0, melody (tune, 0.5, 0.08, 25.0), f }); }
        s.push_back ({ "scoops", 4.2, [base] (double t)
        {
            // every note slides in from three semitones below and falls off at its end; silence between them
            Moment m;
            static constexpr double steps[] = { 0, 4, 7, 5, 2, 0 };
            const int k = juce::jmin (5, (int) (t / 0.7));
            const double l = t - k * 0.7;
            m.aim = l < 0.45 ? base + steps[k] : 0.0;
            m.note = base + steps[k] - 3.0 * (1.0 - smooth (l / 0.14)) - 4.0 * smooth ((l - 0.45) / 0.15);
            m.voice = smooth (l / 0.025) * smooth ((0.6 - l) / 0.06);
            m.breath = 0.08 * m.voice;
            m.vowel = k % 3;
            return m;
        }, plain });
        s.push_back ({ "vowels", 4.0, [base] (double t)
        {
            Moment m;                              // one note, the mouth keeps moving
            m.note = base + 0.15 * std::sin (t * 9.0);
            m.voice = smooth (t / 0.03) * smooth ((4.0 - t) / 0.05);
            m.vowel = 1.0 - std::cos (t * 7.0);
            return m;
        }, plain });
        s.push_back ({ "words", 4.8, [base] (double t)
        {
            // syllables: s, z (hiss over the voice), b (the voice nearly stops), h (breath only)
            Moment m;
            static constexpr double steps[] = { 0, 0, 2, 4, 4, 5, 4, 2, 2, 0, -1, 0 };
            const int k = juce::jmin (11, (int) (t / 0.4)), kind = k % 4;
            const double l = t - k * 0.4;
            m.note = base + steps[juce::jmax (0, k - 1)] + (steps[k] - steps[juce::jmax (0, k - 1)]) * smooth (l / 0.07);
            m.aim = base + (l < 0.035 ? steps[juce::jmax (0, k - 1)] : steps[k]);
            const double c = kind == 2 ? 0.05 : 0.09, in = l < c ? 0.0 : smooth ((l - c) / 0.02), out = smooth ((0.4 - l) / 0.025);
            m.voice = in * out;
            if (l < c)
            {
                const double w = std::sin (juce::MathConstants<double>::pi * l / c);
                if (kind == 0) m.hiss = w;
                if (kind == 1) { m.hiss = 0.6 * w; m.voice = 0.3; }
                if (kind == 2) m.voice = 0.05;
                if (kind == 3) { m.breath = 1.5 * w; }
            }
            m.breath += 0.06 * m.voice;
            m.vowel = k % 3;
            return m;
        }, plain });
        s.push_back ({ "speech", 4.0, [base] (double t)
        {
            Moment m;                              // rap: the pitch never settles
            const double l = std::fmod (t, 0.25);
            m.note = base + 2.5 * std::sin (t * 7.3) + 1.7 * std::sin (t * 17.1);
            m.voice = smooth (l / 0.02) * smooth ((0.21 - l) / 0.03);
            m.breath = 0.12 * m.voice;
            m.vowel = 1.0 + std::sin (t * 11.0);
            return m;
        }, { 0.01, 0.1, 0.08, 0.05, 0.001, 0.3 } });
        return s;
    }
};
