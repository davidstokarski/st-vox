#pragma once
#include "Pitch.h"
#include "NoteChooser.h"

namespace stvox
{

/** Finds the key and the scale of a melody by listening to somebody sing it.

    It hears the notes as they are sung, before Tune moves them, and works out which note is meant each time (NoteChooser), after
    taking off how sharp or flat the singer is on the whole. For every root and scale it then asks how likely such a melody would
    be there: how long each step of the scale is held, and where phrases come to rest. Scales that share their notes (a major key
    and its relative minor) can only be told apart by that second kind of evidence; for Tune and the harmonies they are the same.

    It listens until the answer is clear, for 8 to 25 seconds of singing (pauses don't count). Pentatonic scales are never
    chosen: a melody that has used five notes so far fits a scale of seven too, and that one won't bend the other two later on. */
class KeyFinder
{
public:
    struct Key
    {
        int root = -1;
        Scale scale = Scale::major;
        float likelihood = 0.0f;                         // 0..1
        bool isValid() const noexcept { return root >= 0; }
        ScaleMask mask() const noexcept { return makeScaleMask (scale, root, 0); }
        /** "A Minor", "F# Harm. Minor". */
        juce::String text() const;
    };
    static constexpr int numAnswers = 3;
    using Answers = std::array<Key, numAnswers>;         // the likeliest first

    /** What has been heard of a melody: per pitch class, the seconds the voice rested on it, how often it came and how often a phrase
        ended on it, and the first note. */
    struct Evidence
    {
        std::array<float, 12> held {}, counted {}, ended {};
        int first = -1;
        void add (int note, float seconds, bool endsPhrase) noexcept;
    };
    /** certainty: how likely the notes of the first answer's scale are the right ones, whatever its root is called; 0 if the melody
        has too few different notes to tell, or doesn't stay in any scale. */
    struct Judgement { Answers answers; float certainty = 0.0f; };
    static Judgement judge (const Evidence&) noexcept;

    // Message thread
    void start() noexcept   { beginning.store (true); }
    /** Makes do with what it has heard so far. Answers at once: many hosts send no audio while they are stopped. */
    void finish() noexcept;

    // Any thread
    bool isListening() const noexcept { return listening.load() || beginning.load(); }
    /** 0..1: how much of the singing it needs has been heard. */
    float progress() const noexcept { return heard.load(); }
    /** The answers so far while it listens, the final ones afterwards. */
    Answers getAnswers() const noexcept;
    enum class Outcome { none, found, unclear };
    /** How it ended, once. */
    Outcome takeOutcome() noexcept { return (Outcome) outcome.exchange (0); }

    // Audio thread
    /** Listening, or about to: the pitch has to be followed. */
    bool needsPitch() const noexcept { return listening.load (std::memory_order_relaxed) || beginning.load (std::memory_order_relaxed); }
    void follow (const MarkTrack&, double sampleRate) noexcept;
    /** The marks begin anew. */
    void restart() noexcept { read = -1; }

private:
    void forget() noexcept;
    void endNote (bool endsPhrase) noexcept;
    void publish (const Judgement&) noexcept;
    void conclude() noexcept;

    std::atomic<int> outcome { 0 };
    std::atomic<bool> beginning { false }, listening { false };      // whoever ends the listening gives the outcome
    std::atomic<bool> clear { false };                   // the answers so far are good enough
    std::atomic<float> heard { 0.0f };
    std::array<std::atomic<int>, numAnswers> answers { -1, -1, -1 };      // root + 16 * scale + 1024 * per mille

    // audio thread
    int64_t read = -1;
    NoteChooser chooser;
    Evidence evidence;
    float sung = 0.0f, sinceJudged = 0.0f, silence = 0.0f, length = 0.0f;
    int note = -1;
    float cosine = 0.0f, sine = 0.0f, detune = 0.0f;     // how sharp the singer is, as an angle and in semitones
    float calm = 0.0f, speed = 0.0f;
};

} // namespace stvox
