#pragma once
#include "Pitch.h"
#include "../Scales.h"

namespace stvox
{

/** Finds the key and the scale of a melody by listening to somebody sing it.

    It hears the notes as they are sung, before Tune moves them, and keeps the pitch each one came to rest on as it was: untrained
    singers land between the keys of a piano, so deciding on a semitone note by note would count many of them wrong. Instead every
    scale is tried at every place of its root, in steps of a twentieth of a semitone, and each note tells how likely it would be
    there: near a step of the scale, more so near one that melodies use much, or a slip. How sharp or flat the singer is comes out
    along with the key. "No scale at all" is one of the possibilities, for melodies that wander over all twelve notes. Scales that
    share their notes (a major key and its relative minor) can only be told apart by where phrases come to rest and by the first
    note; for Tune and the harmonies they are the same.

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

    /** What the notes heard so far say: for every scale, and for none at all, how likely they are with its root at each place of
        the octave (as a logarithm); and the notes themselves. */
    struct Evidence
    {
        static constexpr int kFine = 20, kPlaces = 12 * kFine, kScales = 6, kNotes = 128;
        std::array<std::array<float, kPlaces>, kScales + 1> score {};
        std::array<uint8_t, kNotes> notes {};            // their places
        int count = 0;
        /** A note that came to rest on a pitch (a MIDI note with fractions) for so long. */
        void add (float pitch, float seconds, bool endsPhrase) noexcept;
    };
    /** certainty: how likely the notes of the first answer's scale are the right ones, whatever its root is called; 0 if the melody
        has too few different notes to tell. */
    struct Judgement { Answers answers; float certainty = 0.0f; };
    static Judgement judge (const Evidence&) noexcept;

    KeyFinder();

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
    void endNote() noexcept;
    void endPhrase() noexcept;
    Judgement judgeSoFar() const noexcept;
    void publish (const Judgement&) noexcept;
    void conclude() noexcept;

    std::atomic<int> outcome { 0 };
    std::atomic<bool> beginning { false }, listening { false };      // whoever ends the listening gives the outcome
    std::atomic<bool> clear { false };                   // the answers so far are good enough
    std::atomic<float> heard { 0.0f };
    std::array<std::atomic<int>, numAnswers> answers { -1, -1, -1 };      // root + 16 * scale + 1024 * per mille

    // audio thread
    int64_t read = -1;
    Evidence evidence;
    float sung = 0.0f, sinceJudged = 0.0f, silence = 0.0f;
    float calm = 0.0f, speed = 0.0f;                     // the pitch without its trembling, and how fast it moves
    bool sounding = false;
    // the note being sung, and the last one, until it is known whether it ended a phrase
    std::array<float, 80> rested {};                     // seconds on each pitch, in twentieths from two semitones below `origin` on
    float origin = 0.0f, middle = 0.0f, length = 0.0f, away = 0.0f;
    float lastPitch = 0.0f, lastLength = 0.0f;
};

} // namespace stvox
