#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <functional>

/** A synthetic singer for tests and snapshots: glottal pulses through formant resonators, with vibrato, breath and
    consonants. Seeded and deterministic. */
class TestVoice
{
public:
    explicit TestVoice (double sampleRate, int seed = 5) : sr (sampleRate), rng (seed) { setVowel (0); }

    /** 0 "ah", 1 "ee", 2 "oh". Singers open the vowel on high notes, so the first formant never lies below the pitch. */
    void setVowel (int v, double pitchHz = 0.0)
    {
        static constexpr double f[3][5] = { { 700, 1220, 2600, 3400, 4900 }, { 300, 2250, 3000, 3700, 5200 }, { 480, 820, 2500, 3300, 4700 } };
        static constexpr double b[5] = { 90, 110, 170, 250, 500 };
        for (int i = 0; i < 5; ++i)
        {
            const double r = std::exp (-juce::MathConstants<double>::pi * b[i] / sr);
            a1[i] = 2.0 * r * std::cos (juce::MathConstants<double>::twoPi * (i == 0 ? juce::jmax (f[v][0], pitchHz * 1.02) : f[v][i]) / sr);
            a2[i] = -r * r;
        }
    }

    /** One sample at a frequency (0 = silence), amount of voice, breath and sibilance. */
    float next (double hz, double voice = 1.0, double breath = 0.0, double sibilance = 0.0)
    {
        phase += hz / sr;
        if (phase >= 1.0) phase -= std::floor (phase);
        // Rosenberg glottal flow, differentiated
        const double open = 0.6;
        const double flow = phase < open ? 0.5 * (1.0 - std::cos (juce::MathConstants<double>::pi * phase / (open * 0.7)))
                                         * (phase < open * 0.7 ? 1.0 : 0.0) + (phase >= open * 0.7 ? std::cos (juce::MathConstants<double>::halfPi * (phase - open * 0.7) / (open * 0.3)) : 0.0) : 0.0;
        double x = hz > 0.0 ? (flow - lastFlow) * (sr / 48000.0) * voice * 6.0 * (150.0 / juce::jmax (80.0, hz)) : 0.0;
        lastFlow = hz > 0.0 ? flow : 0.0;
        const double noise = rng.nextDouble() * 2.0 - 1.0;
        x += noise * breath * 0.02;

        double y = 3.0 * x;                 // what the resonances leave of the source: the brightness of a close microphone
        static constexpr double g[5] = { 1.0, 0.6, 0.45, 0.4, 0.5 };
        for (int i = 0; i < 5; ++i)
        {
            const double v = x + a1[i] * z1[i] + a2[i] * z2[i];
            z2[i] = z1[i];
            z1[i] = v;
            y += g[i] * v * (i & 1 ? -1.0 : 1.0);
        }
        // sibilance: noise around 7 kHz
        const double k = 1.0 - std::exp (-juce::MathConstants<double>::twoPi * 5000.0 / sr);
        lp += k * (noise - lp);
        const double hp = noise - lp;
        lp2 += (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 9000.0 / sr)) * (hp - lp2);
        ess = (float) (lp2 * sibilance);
        return (float) (y * 0.045);
    }

    /** A sung phrase: notes (MIDI, 0 = rest) of equal length, detuned by `cents`, with vibrato and an "s" before each. */
    static juce::AudioBuffer<float> phrase (double sr, const std::vector<double>& notes, double noteSeconds, double cents = 0.0,
                                            double vibratoCents = 0.0, bool consonants = false, int seed = 5)
    {
        TestVoice v (sr, seed);
        const int each = (int) (sr * noteSeconds);
        juce::AudioBuffer<float> out (2, each * (int) notes.size()), esses (1, out.getNumSamples());
        double note = notes.empty() ? 60.0 : notes[0], level = 0.0;
        int i = 0;
        for (size_t k = 0; k < notes.size(); ++k)
        {
            v.setVowel ((int) k % 3, notes[k] > 0.0 ? 440.0 * std::exp2 ((notes[k] - 69.0) / 12.0) : 0.0);
            for (int j = 0; j < each; ++j, ++i)
            {
                const double t = j / sr;
                const bool ess = consonants && t < 0.09;
                const double goal = notes[k] > 0.0 && ! ess && t < noteSeconds - 0.04 ? 1.0 : 0.0;
                level += (goal - level) * (1.0 - std::exp (-1.0 / (0.012 * sr)));
                if (notes[k] > 0.0) note += (notes[k] - note) * (1.0 - std::exp (-1.0 / (0.010 * sr)));
                const double vib = vibratoCents * std::sin (juce::MathConstants<double>::twoPi * 5.5 * t) * juce::jlimit (0.0, 1.0, (t - 0.2) * 5.0);
                const double hz = 440.0 * std::exp2 ((note + (cents + vib) * 0.01 - 69.0) / 12.0);
                const float s = v.next (hz, level, level, ess && notes[k] > 0.0 ? std::sin (juce::MathConstants<double>::pi * t / 0.09) : 0.0);
                out.setSample (0, i, s);
                out.setSample (1, i, s);
                esses.setSample (0, i, v.ess);
            }
        }
        // vowels peak at -8 dBFS, esses at -14
        if (const float top = out.getMagnitude (0, out.getNumSamples()); top > 0.0f) out.applyGain (0.4f / top);
        if (const float top = esses.getMagnitude (0, out.getNumSamples()); top > 0.0f) for (int c = 0; c < 2; ++c) out.addFrom (c, 0, esses, 0, 0, out.getNumSamples(), 0.2f / top);
        return out;
    }

    float ess = 0.0f;      // the sibilance of the last sample

private:
    double sr, phase = 0.0, lastFlow = 0.0, lp = 0.0, lp2 = 0.0;
    double a1[5] {}, a2[5] {}, z1[5] {}, z2[5] {};
    juce::Random rng;
};
