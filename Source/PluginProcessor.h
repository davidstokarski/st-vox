#pragma once
#include "Params.h"
#include "dsp/Engine.h"

class StVoxProcessor : public st::ProcessorBase,
                       private juce::AudioProcessorValueTreeState::Listener,
                       private juce::AsyncUpdater,
                       private juce::Timer
{
public:
    StVoxProcessor();
    ~StVoxProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    bool acceptsMidi() const override { return true; }
    double getTailLengthSeconds() const override;

    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    std::unique_ptr<juce::Component> createStripView() override;
    int getStripWidth (int height) const override;
    st::InstanceRegistry::Card getCard() const override;

    stvox::Engine& getEngine() noexcept { return engine; }
    const stvox::Engine& getEngine() const noexcept { return engine; }
    double getSampleRateOrDefault() const noexcept { return getSampleRate() > 0.0 ? getSampleRate() : 48000.0; }
    double getBpm() const noexcept { return bpm.load(); }

    /** The settings the parameters describe right now (also used by the displays). Any thread. */
    stvox::EngineSettings readSettings() const noexcept;
    stvox::ScaleMask getScaleMask() const noexcept;
    stvox::Scale getScale() const noexcept { return (stvox::Scale) juce::jlimit (0, stvox::kNumScales - 1, refs.scale.getInt()); }
    bool isStereoMode() const noexcept { return refs.inputMode.getInt() == 1 && getMainBusNumInputChannels() > 1; }
    bool isMixing() const noexcept { return refs.monitoring.getInt() == 1; }

    /** The order of the modules behind Tune. */
    stvox::ModuleOrder getModuleOrder() const noexcept { return stvox::ModuleOrder::fromNumber (refs.order.getInt()); }
    void setModuleOrder (const stvox::ModuleOrder&);

    /** Every ST Vox in the session, this one included. */
    static std::vector<StVoxProcessor*> getAllInstances();
    /** Gives every other ST Vox in the session this one's settings of a group (monitoring, key). Returns how many followed. */
    int copyToAllInstances (stvox::Lock group);

    /** Applies a pending change of latency now (normally done asynchronously on the message thread). */
    void applyPendingChanges();

    //==============================================================================
    /** Locks: groups of global settings that loading a preset leaves alone. Saved with the session. */
    bool isLocked (stvox::Lock) const;
    void setLocked (stvox::Lock, bool);

    /** Shape's analysis of the voice. It belongs to the session (this voice, this microphone), never to a preset. */
    void startShapeAnalysis()       { engine.shape.startAnalysis(); }
    void cancelShapeAnalysis()      { engine.shape.cancelAnalysis(); }
    void clearShapeAnalysis();
    /** Moves a finished analysis into the session state (a timer does this). */
    void storeShapeAnalysis();

    /** Listens to the singer and sets the key and scale once it is clear (KeyFinder). Without a clear answer nothing changes; the
        likeliest keys can be picked by hand. Works with the window closed. */
    void startKeyDetection();
    /** Answers with what has been heard so far. */
    void finishKeyDetection()                         { engine.tune.keyFinder.finish(); }
    const stvox::KeyFinder& getKeyFinder() const noexcept { return engine.tune.keyFinder; }
    /** How the last detection ended. */
    stvox::KeyFinder::Outcome getKeyOutcome() const noexcept { return keyOutcome; }
    void applyKey (const stvox::KeyFinder::Key&);
    /** Takes over the answer of a finished detection (a timer does this). */
    void storeDetectedKey();

    /** Voicings: sets the intervals, octaves and switches of the harmony pairs from a chord voicing. */
    void applyVoicing (int index);

    void stateRestored() override;

private:
    stvox::Engine engine;

    struct Refs
    {
        using Ref = st::params::Ref;
        Ref inGain, inputMode, monitoring, refPitch, root, scale, limiterOn, limiter, outGain, bypass, correctionOn, harmoniesOn, effectsOn, order;
        std::array<Ref, 12> notes;
        Ref tuneOn, tuneSpeed, tuneTolerance, tuneHumanize, tuneShift, tuneFormant;
        Ref gateOn, gateOpen, gateClose, gateHold, gateDepth, gateRelease;
        Ref shapeOn, shapeAmount, shapeTarget, shapeTilt, shapeDynamic;
        Ref essOn, essAmount, essIntensity, essLow, essHigh, essListen;
        Ref eqOn, eqScale, eqOutput;
        struct Band { Ref on, freq, gain, q, slope; };
        std::array<Band, stvox::eqband::count> bands;
        Ref compOn, compType, compAttack, compRelease, compListenCut, compTube, compMix, optoAmount, optoMode, optoOutput, fetAmount, fetRatio, fetOutput, multiAmount, multiPreset, multiOutput;
        Ref satOn, satType, satMix, satDrive, satLowCut, satOutput;
        Ref mainMute, mainLevel, harmLevel, harmWidth, harmRndPitch, harmRndTime, harmLowCut, harmHighCut, harmSnap;
        Ref midiOn, midiHold, midiUnison, midiVoices, midiSpread;
        struct Voice { Ref on, interval, octave, level, pan, formant; };
        std::array<Voice, stvox::limits::numVoices> voices;
        Ref dlyOn, dlyType, dlySync, dlyTime, dlyNote, dlySyncR, dlyTimeR, dlyNoteR, dlyFeedback, dlyMod, dlyDrive, dlyWidth, dlyPingPong, dlyTaps, dlyDiffusion, dlyLow, dlyHigh, dlyMain, dlyHarm, dlyDuck, dlyRoom;
        Ref revOn, revType, revPre, revDecay, revSize, revWidth, revLow, revHigh, revMain, revHarm, revDuck;
        Ref modOn, modType, modSync, modRate, modNote, modDepth, modWidth, modManual, modMain, modHarm, modRoom, modLow, modHigh;
        Ref dblOn, dblSpread, dblDetune, dblTiming, dblTimbre, dblLow, dblHigh, dblLevel, dblRoom;
        void bind (juce::AudioProcessorValueTreeState&);
    } refs;

    st::params::ChangeWatcher watcher { apvts };
    stvox::EngineSettings cachedSettings;
    double cachedBpm = -1.0;
    bool settingsValid = false;
    std::atomic<bool> prepared { false };
    bool wasPlaying = false;
    stvox::KeyFinder::Outcome keyOutcome = stvox::KeyFinder::Outcome::none;
    std::atomic<double> bpm { 120.0 };

    stvox::Engine::Routing wantedRouting() const noexcept;
    void handleMidi (const juce::MidiMessage&) noexcept;
    void updateKeepParameters();
    void restoreShapeProfile();
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override { applyPendingChanges(); }
    void timerCallback() override { storeShapeAnalysis(); storeDetectedKey(); }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StVoxProcessor)
};
