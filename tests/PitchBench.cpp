// How well the voice is followed and rebuilt, in numbers: `StVoxPluginTests --bench [names]` sings the scenarios of Singer.h,
// `--marks in.wav out.csv [tracking]` writes the pitch marks of a recording, `--clips list.txt outdir` follows many recordings.
#include "Singer.h"
#include "dsp/Tune.h"
#include "dsp/Harmonizer.h"
#include "PitchBench.h"
#include "StateCompatShared.h"
#include <iostream>
#include <atomic>
#include <map>
#include <thread>

using namespace stvox;

namespace pitchbench
{

Follow follow (const std::vector<float>& audio, double sr, bool mixing, Tune::Params p)
{
    Follow f;
    Tune tune;
    tune.prepare (sr, (int) (0.05 * sr));
    f.latency = (int) ((mixing ? 0.034 : 0.010) * sr);
    tune.setLatency (f.latency, ! mixing);
    p.on = true;
    int64_t read = 0;
    std::vector<float> x (64);
    const auto total = (int) audio.size() + f.latency;
    f.output.assign (audio.size(), 0.0f);
    for (int pos = 0; pos + 64 <= total; pos += 64)
    {
        for (int i = 0; i < 64; ++i) x[(size_t) i] = pos + i < (int) audio.size() ? audio[(size_t) (pos + i)] : 0.0f;
        float* const ch[] { x.data() };
        tune.process (ch, 1, 64, p, true);
        for (int i = 0; i < 64; ++i)
            if (const int at = pos + i - f.latency; at >= 0 && at < (int) audio.size()) f.output[(size_t) at] = x[(size_t) i];
        for (auto& marks = tune.outputMarks(); read < marks.size(); ++read)
        {
            Mark m = marks[read];
            m.time -= f.latency;
            f.marks.push_back (m);
        }
    }
    return f;
}

/** Level in a third of an octave each, 200 Hz up, every 10 ms. */
static std::vector<std::array<float, 20>> bands (const std::vector<float>& x, double sr)
{
    constexpr int order = 11, size = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<float> d ((size_t) size * 2);
    std::vector<std::array<float, 20>> out;
    for (int pos = 0; pos + size <= (int) x.size(); pos += (int) (sr * 0.01))
    {
        std::fill (d.begin(), d.end(), 0.0f);
        for (int i = 0; i < size; ++i) d[(size_t) i] = x[(size_t) (pos + i)] * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / size));
        fft.performFrequencyOnlyForwardTransform (d.data());
        std::array<float, 20> b {};
        for (int k = 0; k < 20; ++k)
        {
            const double lo = 200.0 * std::exp2 (k / 3.0), hi = lo * std::exp2 (1.0 / 3.0);
            double e = 1.0e-9;
            for (int i = (int) std::ceil (lo * size / sr); i < juce::jmin (size / 2, (int) std::ceil (hi * size / sr)); ++i) e += (double) d[(size_t) i] * d[(size_t) i];
            b[(size_t) k] = (float) (10.0 * std::log10 (e));
        }
        out.push_back (b);
    }
    return out;
}

Score measure (const Singer::Scenario& s, double sr, bool mixing)
{
    const auto take = Singer::sing (sr, s.seconds, s.score, s.flaws);
    Tune::Params p;
    p.retune = false;
    const auto f = follow (take.audio, sr, mixing, p);
    Score r;

    // the pitch, looked up every 2 ms, a little away from where the voice starts and stops
    std::vector<double> cents;
    int voiced = 0, missed = 0, wrong = 0, silent = 0, invented = 0;
    size_t k = 0;
    const auto edge = (int) (0.015 * sr);
    const auto n = (int) take.audio.size();
    for (int i = 0; i < n; i += (int) (0.002 * sr))
    {
        while (k + 1 < f.marks.size() && std::abs (f.marks[k + 1].time - i) <= std::abs (f.marks[k].time - i)) ++k;
        if (f.marks.empty()) break;
        const auto truth = [&] (int at) { return take.note[(size_t) juce::jlimit (0, n - 1, at)]; };
        const bool in = truth (i) > 0.0 && truth (i - edge) > 0.0 && truth (i + edge) > 0.0, out = truth (i) <= 0.0 && truth (i - 2 * edge) <= 0.0 && truth (i + edge) <= 0.0;
        const auto& m = f.marks[k];
        if (in)
        {
            ++voiced;
            if (! m.voiced) { ++missed; continue; }
            const double off = m.note - take.note[(size_t) juce::jlimit (0, n - 1, (int) m.time)];
            if (std::abs (off) > 0.8) ++wrong; else cents.push_back (std::abs (off) * 100.0);
        }
        else if (out) { ++silent; invented += m.voiced; }
    }
    auto at = [] (std::vector<double>& v, double q) { if (v.empty()) return 0.0; std::sort (v.begin(), v.end()); return v[(size_t) (q * (double) (v.size() - 1))]; };
    r.missed = 100.0 * missed / juce::jmax (1, voiced);
    r.wrong = 100.0 * wrong / juce::jmax (1, voiced);
    r.invented = 100.0 * invented / juce::jmax (1, silent);
    r.cents = at (cents, 0.5);
    r.cents95 = at (cents, 0.95);

    // the marks: one per pulse, always at the same point of it
    int steps = 0, slips = 0;
    for (size_t i = 1; i < f.marks.size(); ++i)
    {
        const auto &a = f.marks[i - 1], &b = f.marks[i];
        const int ia = (int) a.time, ib = (int) b.time;
        if (! a.voiced || ! b.voiced || ib + edge >= n || ia < edge || take.note[(size_t) (ia - edge)] <= 0.0 || take.note[(size_t) ib] <= 0.0 || take.note[(size_t) (ib + edge)] <= 0.0) continue;
        ++steps;
        slips += std::abs (take.phase[(size_t) ib] - take.phase[(size_t) ia] - 1.0) > 0.15;
    }
    r.slips = 100.0 * slips / juce::jmax (1, steps);

    // hard tuned: does the voice go straight from one meant note to the next?
    {
        Tune::Params hard;
        hard.speed = 1.0f;
        const auto tuned = follow (take.audio, sr, mixing, hard);
        int meant = 0, other = 0, changes = 0, sung = 0, last = -1;
        double lastAim = 0.0;
        for (auto& m : tuned.marks)
        {
            const int i = juce::jlimit (0, n - 1, (int) m.time);
            const double aim = take.aim[(size_t) i];
            if (! m.voiced || aim <= 0.0) continue;
            ++meant;
            other += std::abs (m.target - aim) > 0.5;
            changes += last >= 0 && m.target != last;
            sung += lastAim > 0.0 && std::abs (aim - lastAim) > 0.5;
            last = m.target;
            lastAim = aim;
        }
        r.off = 100.0 * other / juce::jmax (1, meant);
        r.blips = 10.0 * juce::jmax (0, changes - sung) / s.seconds;
    }

    // transposed, against the same performance sung there
    for (int i = 0; i < 2; ++i)
    {
        const int shift = i == 0 ? 4 : -5;
        p.shift = shift;
        const auto shifted = follow (take.audio, sr, mixing, p);
        const auto ideal = Singer::sing (sr, s.seconds, s.score, s.flaws, shift);
        auto a = bands (shifted.output, sr), b = bands (ideal.audio, sr);
        double top = -200.0;
        for (auto& row : b) for (float v : row) top = juce::jmax (top, (double) v);
        std::vector<double> off;
        for (size_t t = 0; t < a.size(); ++t)
        {
            double sum = 0.0;
            for (size_t q = 0; q < 20; ++q) sum += std::pow (juce::jmax (a[t][q], (float) top - 55.0f) - juce::jmax (b[t][q], (float) top - 55.0f), 2.0);
            off.push_back (std::sqrt (sum / 20.0));
        }
        r.colour += 0.5 * at (off, 0.5);
        r.colour95 += 0.5 * at (off, 0.95);
    }
    return r;
}

struct Job { juce::String what, name; Singer::Scenario s; bool mixing; Score score; };
static std::vector<Job> sing (const std::vector<bool>& modes, const juce::StringArray& names)
{
    std::vector<Job> jobs;
    for (bool mixing : modes)
        for (double base : { 43.0, 55.0, 67.0, 76.0 })
            for (auto& s : Singer::scenarios (base))
                if (names.isEmpty() || names.contains (s.name)) jobs.push_back ({ juce::String (mixing ? "mix " : "trk ") + juce::String ((int) base), s.name, s, mixing, {} });
    std::atomic<size_t> next { 0 };
    std::vector<std::thread> threads;
    for (int i = 0; i < 5; ++i) threads.emplace_back ([&] { for (size_t j; (j = next++) < jobs.size();) jobs[j].score = measure (jobs[j].s, 48000.0, jobs[j].mixing); });
    for (auto& t : threads) t.join();
    return jobs;
}

std::map<juce::String, Score> averages (bool mixing, const juce::StringArray& names)
{
    std::map<juce::String, std::pair<Score, int>> sums;
    for (auto& j : sing ({ mixing }, names)) { sums[j.name].first += j.score; ++sums[j.name].second; }
    std::map<juce::String, Score> out;
    for (auto& [name, sum] : sums) out[name] = sum.first / sum.second;
    return out;
}

double awayFromKey (const Singer::Scenario& s, double sr, bool mixing)
{
    const auto take = Singer::sing (sr, s.seconds, s.score, s.flaws);
    Tune tune;
    tune.prepare (sr, (int) (0.05 * sr));
    const int latency = (int) ((mixing ? 0.034 : 0.010) * sr), more = (int) ((mixing ? 0.012 : 0.006) * sr);
    tune.setLatency (latency, ! mixing);
    Tune::Params p;
    p.on = true;
    p.speed = 0.5f;
    auto harmonies = std::make_unique<Harmonizer>();
    harmonies->prepare (sr);
    harmonies->setLatency (more);
    Harmonizer::Params hp;
    hp.midi = true;
    hp.voices[0] = { true, 0, 0, 1.0f, 0.0f, 0.0f };
    const int key = 5 + (int) std::lround (take.aim[(size_t) (0.3 * sr)]);
    harmonies->noteOn (key);
    std::array<float, 64> x, left, right;
    int sung = 0, away = 0;
    const int n = (int) take.audio.size(), edge = (int) (0.06 * sr);
    for (int pos = 0; pos + 64 <= n; pos += 64)
    {
        std::copy_n (take.audio.data() + pos, 64, x.data());
        float* const ch[] { x.data() };
        tune.process (ch, 1, 64, p, true);
        harmonies->process (x.data(), 64, tune.outputMarks(), 0, hp, 0, left.data(), right.data());
        const int at = pos + 64 - latency - more;
        if (at < edge || at + edge >= n || take.note[(size_t) (at - edge)] <= 0.0 || take.note[(size_t) at] <= 0.0 || take.note[(size_t) (at + edge)] <= 0.0) continue;
        const float note = harmonies->meterNote[0].load();
        if (note <= 0.0f) continue;
        ++sung;
        away += std::abs (note - (float) key) > 0.3f;
    }
    return 100.0 * away / juce::jmax (1, sung);
}

double weakestStart (double sr, bool mixing)
{
    const compat::RenderSpec spec { "", "", sr };
    const auto in = compat::makeSignal (spec);
    Tune::Params p;
    p.retune = false;
    p.shift = 7;
    const auto out = follow (std::vector<float> (in.getReadPointer (0), in.getReadPointer (0) + in.getNumSamples()), sr, mixing, p).output;
    auto level = [&] (double from, double to)
    {
        double sum = 1.0e-12;
        for (int i = (int) (from * sr); i < (int) (to * sr); ++i) sum += (double) out[(size_t) i] * out[(size_t) i];
        return 10.0 * std::log10 (sum / ((to - from) * sr));
    };
    double worst = 0.0;
    for (int k : { 0, 1, 2, 4, 5 })             // the sung ones of its six notes; each begins with 90 ms of "s"
    {
        const double start = k * compat::kSeconds / 6.0;
        worst = juce::jmax (worst, level (start + 0.36, start + 0.46) - level (start + 0.13, start + 0.23));
    }
    return worst;
}

int run (const juce::StringArray& args)
{
    juce::StringArray names;
    for (auto& a : args) if (! a.startsWith ("--")) names.add (a);
    const auto jobs = sing ({ true, false }, names);

    const bool all = args.contains ("--all");
    auto line = [] (const juce::String& name, const Score& s)
    {
        std::cout << name.paddedRight (' ', 18);
        for (double v : { s.missed, s.wrong, s.invented, s.slips, s.cents, s.cents95, s.colour, s.colour95, s.off, s.blips }) std::cout << juce::String (v, 2).paddedLeft (' ', 9);
        std::cout << "\n";
    };
    std::cout << juce::String().paddedRight (' ', 18) << "  missed%   wrong%  invent%   slips%    cents  cents95   colour colour95     off%    blips\n";
    for (bool mixing : { true, false })
    {
        std::map<juce::String, std::pair<Score, int>> groups;
        std::pair<Score, int> total;
        for (auto& j : jobs)
        {
            if (j.mixing != mixing) continue;
            if (all) line (j.what + " " + j.name, j.score);
            for (auto* g : { &groups[j.name], &total }) { g->first += j.score; ++g->second; }
        }
        for (auto& [name, g] : groups) line (juce::String (mixing ? "mixing " : "tracking ") + name, g.first / g.second);
        line (mixing ? "MIXING" : "TRACKING", total.first / juce::jmax (1, total.second));
    }
    return 0;
}

//==============================================================================
namespace
{
    struct Song
    {
        struct Note { double at, length, note, miss; bool last; };      // last: a rest follows
        std::vector<Note> notes;
        double off = 0.0, vibrato = 0.0;

        Song (juce::Random& random, double seconds, int root, stvox::ScaleMask mask, bool keyless, double most)
        {
            const int home = 60 + root - (root > 6 ? 12 : 0);
            int now = home;
            for (double t = 0.1; t < seconds; t += 0.35 + 0.6 * random.nextDouble())
            {
                const int count = 5 + random.nextInt (6);
                for (int i = 0; i < count; ++i)
                {
                    const bool last = i == count - 1;
                    static constexpr double lengths[] { 0.2, 0.3, 0.45, 0.7 };
                    static constexpr int steps[] { 1, -1, 1, -1, 2, -2, 0, 3, -4 }, rests[] { 0, 0, 0, 2, 4 };
                    const double length = lengths[random.nextInt (4)] * (last ? 1.8 : 1.0);
                    if (keyless) now = home - 5 + random.nextInt (13);
                    else if (last && random.nextFloat() < 0.6f) now = moveInScale (home, rests[random.nextInt (5)], mask);
                    else if (const int to = moveInScale (now, steps[random.nextInt (9)], mask); std::abs (to - home) > 9) now = home;
                    else now = to;
                    notes.push_back ({ t, length, (double) now, most * (random.nextDouble() + random.nextDouble() - 1.0), last });
                    t += length;
                }
            }
            off = -0.35 + 0.6 * random.nextDouble();
            vibrato = 0.2 + 0.6 * random.nextDouble();
        }

        Singer::Moment at (double t) const
        {
            const auto smooth = [] (double x) { return Singer::smooth (x); };
            Singer::Moment m;
            auto next = std::upper_bound (notes.begin(), notes.end(), t, [] (double time, const Note& n) { return time < n.at; });
            m.note = notes.front().note;
            if (next == notes.begin()) return m;
            const auto& n = *std::prev (next);
            const Note* before = std::prev (next) == notes.begin() ? nullptr : &*std::prev (next, 2);
            const bool begins = before == nullptr || before->last;
            const double local = t - n.at, to = n.note + n.miss, from = begins ? to - 1.5 : before->note + before->miss;
            m.note = from + (to - from) * smooth (local / 0.09) + off + vibrato * std::sin (35.0 * t) * smooth ((local - 0.2) / 0.2);
            m.voice = local < n.length ? (begins ? smooth (local / 0.03) : 1.0) * (n.last ? smooth ((n.length - local) / 0.05) : 1.0) : 0.0;
            m.breath = 0.08 * m.voice;
            m.vowel = 1.0 + std::sin (3.0 * t);
            return m;
        }
    };
}

KeyScore keysFound (bool mixing, int rounds, int seed, double miss)
{
    constexpr double sr = 44100.0, seconds = 40.0;
    const int total = rounds * 26;                       // 12 keys, major and minor, and two without a key
    std::vector<KeyScore> parts ((size_t) total);
    std::atomic<int> next { 0 };
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < juce::jlimit (1u, 6u, std::thread::hardware_concurrency()); ++t)
        threads.emplace_back ([&]
        {
            for (int job; (job = next++) < total;)
            {
                auto& s = parts[(size_t) job];
                juce::Random random (seed * 1000 + job);
                const int root = job % 12;
                const bool keyless = job % 26 >= 24;
                const auto scale = job % 26 < 12 ? Scale::major : Scale::naturalMinor;
                const auto mask = makeScaleMask (scale, root, 0);
                const Song song (random, seconds - 2.0, root, mask, keyless, miss);
                Singer::Flaws flaws;
                flaws.jitter = 0.008; flaws.shimmer = 0.08; flaws.room = 0.1; flaws.noise = 0.0005;
                const auto take = Singer::sing (sr, seconds, [&] (double at) { return song.at (at); }, flaws);

                Tune tune;
                tune.prepare (sr, 2205);
                tune.setLatency (mixing ? 1499 : 441, ! mixing);
                Tune::Params p;
                p.on = false;
                tune.keyFinder.start();
                std::array<float, 64> block {};
                float* channels[] { block.data() };
                size_t pos = 0;
                for (; pos + block.size() <= take.audio.size() && tune.keyFinder.isListening(); pos += block.size())
                {
                    std::copy_n (take.audio.data() + pos, block.size(), block.data());
                    tune.process (channels, 1, (int) block.size(), p, true);
                }
                tune.keyFinder.finish();
                const bool found = tune.keyFinder.takeOutcome() == KeyFinder::Outcome::found;
                const auto key = tune.keyFinder.getAnswers()[0];
                if (keyless) { s.keyless = 1; s.keylessAnswered = found; continue; }
                s.songs = 1;
                if (! found) continue;
                s.answered = 1;
                s.sameNotes = key.mask() == mask;
                s.exact = key.root == root && key.scale == scale;
                s.seconds = (double) pos / sr;
            }
        });
    for (auto& t : threads) t.join();
    KeyScore sum;
    for (auto& s : parts)
    {
        sum.songs += s.songs; sum.answered += s.answered; sum.sameNotes += s.sameNotes; sum.exact += s.exact;
        sum.keyless += s.keyless; sum.keylessAnswered += s.keylessAnswered; sum.seconds += s.seconds;
    }
    sum.seconds /= juce::jmax (1, sum.answered);
    return sum;
}

int changesBetweenNotes (int seed)
{
    juce::Random random (seed);
    NoteChooser chooser;
    double tremble = 0.0;
    int last = -1, changes = 0;
    constexpr double sr = 48000.0, seconds = 1.0 / 260.0;
    for (int i = 0; i < (int) (10.0 / seconds); ++i)
    {
        tremble += 0.03 * (random.nextDouble() * 2.0 - 1.0) - 0.04 * tremble;
        Mark m;
        m.time = i * seconds * sr;
        m.period = (float) (seconds * sr);
        m.voiced = true;
        m.note = (float) (60.5 + tremble);
        const int note = chooser.choose (m, seconds, kChromaticMask, nullptr, sr);
        changes += last >= 0 && note != last;
        last = note;
    }
    return changes;
}

static int writeWav (const juce::String& path, const std::vector<float>& audio, double sr)
{
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (path);
    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    const float* const channels[] { audio.data() };
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sr).withNumChannels (1).withBitsPerSample (24));
    return writer != nullptr && writer->writeFromFloatArrays (channels, 1, (int) audio.size()) ? 0 : 1;
}

/** `--sing name base in.wav [shift ideal.wav shifted.wav]`: a scenario as a recording, the same sung elsewhere, and transposed there by Tune. */
int writeScenario (const juce::StringArray& args)
{
    for (auto& s : Singer::scenarios (args[1].getDoubleValue()))
    {
        if (s.name != args[0]) continue;
        const auto take = Singer::sing (48000.0, s.seconds, s.score, s.flaws);
        int failed = writeWav (args[2], take.audio, 48000.0);
        if (args.size() < 6) return failed;
        Tune::Params p;
        p.retune = false;
        p.shift = args[3].getIntValue();
        failed += writeWav (args[4], Singer::sing (48000.0, s.seconds, s.score, s.flaws, p.shift).audio, 48000.0);
        return failed + writeWav (args[5], follow (take.audio, 48000.0, true, p).output, 48000.0);
    }
    return 1;
}

int writeMarks (const juce::StringArray& args)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (cwd.getChildFile (args[0])));
    if (reader == nullptr) { std::cout << "can't read " << args[0] << "\n"; return 1; }
    juce::AudioBuffer<float> in (2, (int) reader->lengthInSamples);
    reader->read (&in, 0, in.getNumSamples(), 0, true, true);
    std::vector<float> mono ((size_t) in.getNumSamples());
    for (int i = 0; i < in.getNumSamples(); ++i) mono[(size_t) i] = 0.5f * (in.getSample (0, i) + in.getSample (1, i));
    Tune::Params p;
    p.retune = false;
    const auto f = follow (mono, reader->sampleRate, ! args.contains ("tracking"), p);
    juce::String text ("time,voiced,period,left,note\n");
    for (auto& m : f.marks) text << juce::String (m.time / reader->sampleRate, 6) << "," << (m.voiced ? 1 : 0) << "," << m.period << "," << m.left << "," << m.note << "\n";
    cwd.getChildFile (args[1]).replaceWithText (text);
    return 0;
}

/** `--clips list.txt outdir`: a list of recordings, one `path[;scale mask]` per line. Writes what hard tuning in that scale makes of
    each (`name.mixing.csv`: the voice, `name.mixing.tuned.csv`, `name.mixing.third.csv`: a harmony a third above; the same for
    tracking) and `keys.csv`, the key found in it, with the seconds it took. */
int followClips (const juce::StringArray& args)
{
    const auto cwd = juce::File::getCurrentWorkingDirectory(), out = cwd.getChildFile (args[1]);
    out.createDirectory();
    juce::StringArray lines;
    lines.addLines (cwd.getChildFile (args[0]).loadFileAsString());
    lines.removeEmptyStrings();
    std::vector<juce::String> keys ((size_t) lines.size() * 2);
    std::atomic<int> next { 0 };
    std::vector<std::thread> threads;
    for (unsigned t = 0; t < juce::jlimit (1u, 6u, std::thread::hardware_concurrency()); ++t)
        threads.emplace_back ([&]
        {
            juce::AudioFormatManager formats;
            formats.registerBasicFormats();
            for (int job; (job = next++) < lines.size() * 2;)
            {
                const auto file = cwd.getChildFile (lines[job / 2].upToFirstOccurrenceOf (";", false, false));
                const bool mixing = job % 2 == 0;
                std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
                if (reader == nullptr) { keys[(size_t) job] = "can't read " + file.getFullPathName() + "\n"; continue; }
                juce::AudioBuffer<float> in (2, (int) reader->lengthInSamples);
                reader->read (&in, 0, in.getNumSamples(), 0, true, true);
                std::vector<float> mono ((size_t) in.getNumSamples());
                for (int i = 0; i < in.getNumSamples(); ++i) mono[(size_t) i] = 0.5f * (in.getSample (0, i) + in.getSample (1, i));
                const double sr = reader->sampleRate;

                Tune::Params p;
                p.speed = 1.0f;
                p.scale = Scale::major;
                if (lines[job / 2].containsChar (';')) p.mask = (ScaleMask) lines[job / 2].fromFirstOccurrenceOf (";", false, false).getIntValue();
                juce::String text ("time,voiced,out,target\n");
                for (auto& m : follow (mono, sr, mixing, p).marks) text << juce::String (m.time / sr, 5) << "," << (m.voiced ? 1 : 0) << "," << juce::String (m.note, 3) << "," << m.target << "\n";
                const auto name = file.getFileNameWithoutExtension(), way = juce::String (mixing ? "mixing" : "tracking");
                out.getChildFile (name + "." + way + ".tuned.csv").replaceWithText (text);
                p.retune = false;
                text = "time,voiced,note\n";
                for (auto& m : follow (mono, sr, mixing, p).marks) text << juce::String (m.time / sr, 5) << "," << (m.voiced ? 1 : 0) << "," << juce::String (m.note, 3) << "\n";
                out.getChildFile (name + "." + way + ".csv").replaceWithText (text);

                std::array<float, 64> block {}, left {}, right {};
                {
                    Tune lead;
                    lead.prepare (sr, (int) (0.05 * sr));
                    const int latency = (int) ((mixing ? 0.034 : 0.010) * sr), more = (int) ((mixing ? 0.012 : 0.006) * sr);
                    lead.setLatency (latency, ! mixing);
                    auto harmonies = std::make_unique<Harmonizer>();
                    harmonies->prepare (sr);
                    harmonies->setLatency (more);
                    Harmonizer::Params hp;
                    hp.on = true;
                    hp.scale = p.scale;
                    hp.mask = p.mask;
                    hp.voices[0] = { true, 2, 0, 1.0f, 0.0f, 0.0f };
                    p.on = p.retune = true;
                    p.speed = 0.5f;
                    text = "time,note\n";
                    for (size_t at = 0; at + block.size() <= mono.size(); at += block.size())
                    {
                        std::copy_n (mono.data() + at, block.size(), block.data());
                        float* const ch[] { block.data() };
                        lead.process (ch, 1, (int) block.size(), p, true);
                        harmonies->process (block.data(), (int) block.size(), lead.outputMarks(), 0, hp, 0, left.data(), right.data());
                        text << juce::String (((double) at + 64.0 - latency - more) / sr, 5) << "," << juce::String (harmonies->meterNote[0].load(), 3) << "\n";
                    }
                    out.getChildFile (name + "." + way + ".third.csv").replaceWithText (text);
                    p.on = false;
                }

                Tune tune;
                tune.prepare (sr, (int) (0.05 * sr));
                tune.setLatency ((int) ((mixing ? 0.034 : 0.010) * sr), ! mixing);
                tune.keyFinder.start();
                float* channels[] { block.data() };
                size_t pos = 0;
                for (; pos + block.size() <= mono.size() && tune.keyFinder.isListening(); pos += block.size())
                {
                    std::copy_n (mono.data() + pos, block.size(), block.data());
                    tune.process (channels, 1, (int) block.size(), p, true);
                }
                tune.keyFinder.finish();
                auto& line = keys[(size_t) job];
                line << name << "," << way << "," << (tune.keyFinder.takeOutcome() == KeyFinder::Outcome::found ? 1 : 0) << "," << juce::String ((double) pos / sr, 1);
                for (auto& k : tune.keyFinder.getAnswers()) line << "," << k.text() << "," << (k.isValid() ? (int) k.mask() : 0) << "," << k.likelihood;
                line << "\n";
            }
        });
    for (auto& t : threads) t.join();
    juce::String all;
    for (auto& k : keys) all << k;
    out.getChildFile ("keys.csv").replaceWithText (all);
    return 0;
}

} // namespace pitchbench
