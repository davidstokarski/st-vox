// What fixtures/capture/capture.mm (hosts the released plug-in) and StateCompat.cpp (the current code) both do to make the
// reference sound. Changing anything here, or the singer in Voice.h, makes the references in fixtures/ useless.
#pragma once
#include "Voice.h"
#include <map>

namespace compat
{

struct RenderSpec
{
    const char* name;
    const char* state;
    double rate = 48000.0;
    int block = 512, ins = 2, outs = 2;
    int midi = 0;              // 1: chords while it plays, 2: short notes
    double tempo = 0.0;        // of the host; 0: the host has no transport at all. It stops after 80 %
    bool automation = false;   // parameters move while it plays
    bool warm = false;         // loaded into an instance that is already running, then played; else loaded first, as a project opens
    bool badInput = false;     // a few broken samples (NaN, infinity, far too loud)
};

inline const std::vector<RenderSpec>& renderSpecs()
{
    static const std::vector<RenderSpec> specs = []
    {
        std::vector<RenderSpec> s
        {
            { "default",          "default" },
            { "default_mono",     "default",         48000.0, 512, 1, 1 },
            { "default_1_to_2",   "default",         44100.0, 256, 1, 2 },
            { "dense",            "dense" },
            { "chain",            "chain" },
            { "chain_44k_333",    "chain",           44100.0, 333 },
            { "chain_96k_1024",   "chain",           96000.0, 1024 },
            { "chain_48k_64",     "chain",           48000.0, 64 },
            { "chain_mono",       "chain",           48000.0, 512, 1, 1 },
            { "chain_bad_input",  "chain",           48000.0, 512, 2, 2, 0, 0.0, false, false, true },
            { "chain_warm",       "chain",           48000.0, 512, 2, 2, 0, 0.0, false, true },
            { "chain_stereo",     "chain_stereo" },
            { "chain_tracking",   "chain_tracking" },
            { "tracking_stereo",  "tracking_stereo", 44100.0, 128 },
            { "tracking_no_tune", "tracking_no_tune" },
            { "automation",       "chain",           48000.0, 512, 2, 2, 0, 0.0, true },
            { "automation_64",    "harmonies",       44100.0, 64, 2, 2, 0, 0.0, true },
            { "bypass",           "bypass" },
            { "ordered",          "ordered" },
            { "shape",            "shape_heard" },
            { "shape_warm",       "shape_heard",     48000.0, 512, 2, 2, 0, 0.0, false, true },
            { "shape_tracking",   "shape_tracking" },
            { "shape_44k_mono",   "shape_heard",     44100.0, 512, 1, 1 },
            { "comp_fet",         "comp_fet" },
            { "comp_multi",       "comp_multi" },
            { "harmonies",        "harmonies" },
            { "harmonies_track",  "harmonies_tracking", 48000.0, 128 },
            { "voicing",          "voicing" },
            { "midi",             "midi",            48000.0, 512, 2, 2, 1 },
            { "midi_notes",       "midi",            44100.0, 256, 2, 2, 2 },
            { "midi_hold",        "midi_hold",       48000.0, 512, 2, 2, 1, 97.0 },
            { "midi_unison",      "midi_unison",     48000.0, 512, 2, 2, 1 },
            { "effects",          "effects" },
            { "effects_tempo",    "effects",         48000.0, 512, 2, 2, 0, 143.0 },
            { "effects_other",    "effects_other" },
            { "effects_96k",      "effects_other",   96000.0, 512 },
            { "key",              "key_custom" },
            { "undo",             "undo" },
            { "ab_b",             "ab_b" },
            { "random0",          "random0",         48000.0, 512, 2, 2, 1 },
            { "random1",          "random1",         48000.0, 512, 2, 2, 1 },
            { "random2",          "random2",         48000.0, 512, 2, 2, 1 },
            { "random3",          "random3",         48000.0, 512, 2, 2, 1 },
            { "random4",          "random4",         48000.0, 512, 2, 2, 1 },
            { "random5",          "random5",         48000.0, 512, 2, 2, 1 },
        };
        // every factory preset ("Play the Keys" needs some)
        static juce::StringArray names;
        for (int i = 0; i < 39; ++i) names.add ("preset" + juce::String (i).paddedLeft ('0', 2));
        for (auto& n : names) s.push_back ({ n.toRawUTF8(), n.toRawUTF8(), 48000.0, 512, 2, 2, 1 });
        return s;
    }();
    return specs;
}

constexpr double kSeconds = 3.2;
inline int renderBlocks (const RenderSpec& s) { return juce::roundToInt (kSeconds * s.rate / s.block); }
/** One hash covers this many blocks (at least 4096 samples). */
inline int blocksPerHash (const RenderSpec& s) { return (4096 + s.block - 1) / s.block; }
inline int numHashes (const RenderSpec& s) { return (renderBlocks (s) + blocksPerHash (s) - 1) / blocksPerHash (s); }

/** The stretches kept as samples, in seconds: in the first note, in the second, after the third, in the pause, in the last. */
constexpr double kKeptTimes[] = { 0.42, 0.93, 1.63, 2.02, 2.91 };
constexpr int kKeptSamples = 48;
constexpr int kKeptPieces = (int) std::size (kKeptTimes);
/** Besides them, the level of every 50 ms (RMS, all channels): for other CPUs, see StateCompat.cpp. */
constexpr int kLevels = 64;

/** The test singer: six notes with an "s" before each, a little flat and with vibrato, and a pause. The second channel is the
    same voice, quieter, later and with another breath. All in doubles and rounded to 2^-20, so that every compiler and CPU
    makes the same floats. */
inline juce::AudioBuffer<float> makeSignal (const RenderSpec& spec)
{
    const double sr = spec.rate;
    const int n = renderBlocks (spec) * spec.block;
    static constexpr double notes[] = { 57, 60, 64, 0, 62, 59, 57 };
    constexpr double length = kSeconds / 6.0;
    std::vector<double> left ((size_t) n, 0.0), right ((size_t) n, 0.0);

    TestVoice voice (sr, 5), breath (sr, 8);
    double note = notes[0], level = 0.0;
    int last = -1;
    const double toLevel = 1.0 - std::exp (-1.0 / (0.012 * sr)), toNote = 1.0 - std::exp (-1.0 / (0.010 * sr));
    const int late = juce::roundToInt (0.0003 * sr);
    for (int i = 0; i < n; ++i)
    {
        const double at = i / sr;
        const int k = (int) (at / length);
        const double t = at - k * length, goalNote = notes[k];
        const bool sung = goalNote > 0.0, ess = t < 0.09;
        if (k != last) { last = k; voice.setVowel (k % 3, sung ? 440.0 * std::exp2 ((goalNote - 69.0) / 12.0) : 0.0); }
        level += ((sung && ! ess && t < length - 0.04 ? 1.0 : 0.0) - level) * toLevel;
        if (sung) note += (goalNote - note) * toNote;
        const double vibrato = 32.0 * std::sin (juce::MathConstants<double>::twoPi * 5.5 * t) * juce::jlimit (0.0, 1.0, (t - 0.2) * 5.0);
        const double hz = 440.0 * std::exp2 ((note + (-28.0 + vibrato) * 0.01 - 69.0) / 12.0);
        const double loud = 0.55 + 0.45 * std::cos (0.9 * k);                  // louder and softer notes
        const double s = voice.next (hz, level * loud, level, ess && sung ? std::sin (juce::MathConstants<double>::pi * t / 0.09) : 0.0);
        const double v = 0.9 * s + 0.35 * voice.ess + 0.0002 * breath.next (0.0, 0.0, 1.0);
        left[(size_t) i] = v;
        if (i + late < n) right[(size_t) (i + late)] += 0.7 * v;
        right[(size_t) i] += 0.02 * breath.next (0.0, 0.0, 1.0);
    }
    juce::AudioBuffer<float> b (spec.ins, n);
    for (int c = 0; c < spec.ins; ++c)
        for (int i = 0; i < n; ++i)
            b.setSample (c, i, (float) (std::floor ((c == 0 ? left : right)[(size_t) i] * 1048576.0 + 0.5) / 1048576.0));
    if (spec.badInput)
        for (int c = 0; c < spec.ins; ++c)
        {
            b.setSample (c, (int) (0.60 * sr), std::numeric_limits<float>::quiet_NaN());
            b.setSample (c, (int) (1.30 * sr), std::numeric_limits<float>::infinity());
            b.setSample (c, (int) (2.45 * sr), 50.0f);
        }
    return b;
}

/** The keys played in block `b`. */
inline juce::MidiBuffer keysFor (const RenderSpec& spec, int b)
{
    struct Key { double at; int note; bool down; };
    static const std::vector<Key> chords { { 0.05, 57, true }, { 0.05, 60, true }, { 0.051, 64, true }, { 1.02, 60, false }, { 1.03, 62, true }, { 1.6, 57, false }, { 1.6, 62, false },
                                           { 1.61, 64, false }, { 2.1, 55, true }, { 2.1, 59, true }, { 2.1, 62, true }, { 2.1, 67, true }, { 2.9, 67, false } };
    static const std::vector<Key> notes { { 0.1, 69, true }, { 0.35, 69, false }, { 0.5, 72, true }, { 0.62, 71, true }, { 0.63, 72, false }, { 1.2, 71, false }, { 1.25, 48, true }, { 2.3, 48, false },
                                          { 2.31, 76, true } };
    juce::MidiBuffer m;
    if (spec.midi == 0) return m;
    for (auto& k : spec.midi == 1 ? chords : notes)
        if (const int s = (int) (k.at * spec.rate) - b * spec.block; s >= 0 && s < spec.block)
            m.addEvent (k.down ? juce::MidiMessage::noteOn (1, k.note, (juce::uint8) 100) : juce::MidiMessage::noteOff (1, k.note), s);
    return m;
}

/** A host's transport. */
struct Transport : juce::AudioPlayHead
{
    const RenderSpec* spec = nullptr;
    int b = 0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setBpm (spec->tempo);
        p.setIsPlaying (b < renderBlocks (*spec) * 4 / 5);
        p.setTimeInSamples ((juce::int64) b * spec->block);
        p.setTimeInSeconds ((double) b * spec->block / spec->rate);
        p.setPpqPosition ((double) b * spec->block / spec->rate * spec->tempo / 60.0);
        return p;
    }
};

/** Automation before block `b`: calls set (parameter ID, normalised value). Nothing that changes the latency: plug-ins follow
    that on the message thread, whenever it has time. */
template <typename Set>
void automate (const RenderSpec& spec, int b, Set&& set)
{
    const int every = juce::jmax (1, 512 / spec.block);
    if (b % every != 0) return;
    const int k = b / every, all = renderBlocks (spec) / every;
    const float t = (float) k / (float) all;
    set ("out_gain", 0.5f + 0.06f * t - 0.01f * (float) (k % 3));
    set ("tune_speed", 0.2f + 0.8f * t);
    set ("tune_formant", 0.5f + 0.2f * t);
    set ("eq4_gain", 0.4f + 0.3f * t);
    set ("eq4_freq", 0.45f + 0.2f * t);
    set ("opto_amount", 0.7f - 0.5f * t);
    set ("sat_mix", 0.5f * t);
    set ("v1_level", 0.8f - 0.3f * t);
    set ("v2_pan", t);
    set ("harm_width", 1.0f - 0.5f * t);
    set ("rev_decay", 0.5f + 0.2f * t);
    set ("dly_main", 0.5f * t);
    set ("mod_depth", 1.0f - t);
    if (k == all / 8) set ("tune_shift", 14.0f / 24.0f);
    if (k == all / 5) set ("gate_open", 0.6f);
    if (k == all / 4) set ("corr_order", 400.0f / 719.0f);
    if (k == all / 3) set ("dly_on", 1.0f);
    if (k == all / 3 + 9) set ("v3_on", 1.0f);
    if (k == all / 2) set ("scale", 0.0f);
    if (k == all * 5 / 8) set ("comp_type", 1.0f);
    if (k == all * 3 / 4) set ("bypass", 1.0f);
    if (k == all * 3 / 4 + 12) set ("bypass", 0.0f);
}

constexpr juce::uint32 kHashStart = 2166136261u;
inline juce::uint32 hashOf (const void* data, size_t size, juce::uint32 h = kHashStart)   // FNV-1a
{
    for (auto* p = static_cast<const juce::uint8*> (data); size > 0; --size) h = (h ^ *p++) * 16777619u;
    return h;
}

struct Rendered
{
    juce::uint32 input = kHashStart;    // of everything that went in
    std::vector<juce::uint32> hashes;   // of the raw floats that came out, blocksPerHash() blocks each
    std::vector<float> kept;            // per stretch: kKeptSamples of the left channel, then the right
    std::vector<float> levels;          // kLevels RMS values in dB
    float peak = 0.0f;
};

/** From a new instance to one ready for the first block. The steps are the same in the capture and in the test, down to the
    number of silent blocks: the harmonies' random movement goes on from where it was. */
template <typename Prepare, typename Load, typename Silence, typename Pump>
void makeReady (const RenderSpec& spec, Prepare&& prepare, Load&& load, Silence&& silence, Pump&& pump)
{
    if (! spec.warm) { load(); pump(); prepare(); return; }
    prepare(); silence (3);
    load(); silence (2);
    pump(); silence (4);
    prepare();
}

/** Plays the signal, block by block. process (buffer, midi, block index). */
template <typename Process, typename Set>
Rendered play (const RenderSpec& spec, Process&& process, Set&& set)
{
    const auto signal = makeSignal (spec);
    Rendered out;
    for (int c = 0; c < spec.ins; ++c) out.input = hashOf (signal.getReadPointer (c), (size_t) signal.getNumSamples() * sizeof (float), out.input);

    juce::AudioBuffer<float> buf (juce::jmax (spec.ins, spec.outs), spec.block), result (spec.outs, signal.getNumSamples());
    juce::uint32 h = kHashStart;
    const int blocks = renderBlocks (spec), per = blocksPerHash (spec);
    for (int b = 0; b < blocks; ++b)
    {
        if (spec.automation) automate (spec, b, set);
        buf.clear();
        for (int c = 0; c < spec.ins; ++c) buf.copyFrom (c, 0, signal, c, b * spec.block, spec.block);
        auto midi = keysFor (spec, b);
        process (buf, midi, b);
        for (int c = 0; c < spec.outs; ++c)
        {
            h = hashOf (buf.getReadPointer (c), (size_t) spec.block * sizeof (float), h);
            result.copyFrom (c, b * spec.block, buf, c, 0, spec.block);
        }
        if ((b + 1) % per == 0 || b + 1 == blocks) { out.hashes.push_back (h); h = kHashStart; }
    }
    for (double t : kKeptTimes)
        for (int c = 0; c < spec.outs; ++c)
        {
            const auto* p = result.getReadPointer (c, (int) (t * spec.rate));
            out.kept.insert (out.kept.end(), p, p + kKeptSamples);
        }
    const int stretch = result.getNumSamples() / kLevels;
    for (int k = 0; k < kLevels; ++k)
    {
        double sum = 0.0;
        for (int c = 0; c < spec.outs; ++c)
            for (int i = k * stretch; i < (k + 1) * stretch; ++i) sum += (double) result.getSample (c, i) * result.getSample (c, i);
        out.levels.push_back ((float) (10.0 * std::log10 (sum / (stretch * spec.outs) + 1.0e-12)));
    }
    out.peak = result.getMagnitude (0, result.getNumSamples());
    return out;
}

/** Texts a user might type into a value field, besides the ones the plug-in shows. */
inline const std::vector<const char*>& typedTexts()
{
    static const std::vector<const char*> t { "", "0", "1", "46", "-46", "-46.27 dB", "+3", "12,5", "50%", "33.3 %", "250", "1000", "-200", "0.2 s", "1.5s", "20 ms", "1k", "3.5 kHz",
                                              "on", "off", "On", "Off", "true", "-inf", "full", "abc", "  -30  ", "C", "c", "20L", "35 r", "R", "1/8", "1/4D", "F#", "Tape", "Hall", "2 st" };
    return t;
}

} // namespace compat
