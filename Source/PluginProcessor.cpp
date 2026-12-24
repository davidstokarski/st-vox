#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "FactoryPresets.h"
#include "ui/Strip.h"
#include "ui/Style.h"

using namespace stvox;

namespace
{
    constexpr int kChunk = 64;   // parameter update granularity (samples)
    const juce::Identifier kLocks { "locks" }, kProfile { "shapeProfile" };

    /** A level parameter whose lowest value is silence. */
    float levelGain (float db) noexcept { return db <= limits::levelOff + 0.05f ? 0.0f : st::dsp::dbToGain (db); }
}

void StVoxProcessor::Refs::bind (juce::AudioProcessorValueTreeState& s)
{
    auto b = [&s] (Ref& r, const juce::String& id) { r.bind (s, id); };
    b (inGain, ids::inputGain);          b (inputMode, ids::inputMode);       b (monitoring, ids::monitoring);
    b (refPitch, ids::refPitch);         b (root, ids::root);                 b (scale, ids::scale);
    b (limiterOn, ids::limiterOn);       b (limiter, ids::limiter);           b (outGain, ids::outputGain);
    b (bypass, ids::bypass);             b (correctionOn, ids::correctionOn); b (harmoniesOn, ids::harmoniesOn);
    b (effectsOn, ids::effectsOn);       b (order, ids::moduleOrder);
    for (int i = 0; i < 12; ++i) b (notes[(size_t) i], ids::customNote (i));

    b (tuneOn, ids::tuneOn);             b (tuneSpeed, ids::tuneSpeed);
    b (tuneTolerance, ids::tuneTolerance); b (tuneHumanize, ids::tuneHumanize); b (tuneShift, ids::tuneShift);
    b (tuneFormant, ids::tuneFormant);
    b (gateOn, ids::gateOn);             b (gateOpen, ids::gateOpen);         b (gateClose, ids::gateClose);
    b (gateHold, ids::gateHold);         b (gateDepth, ids::gateDepth);       b (gateRelease, ids::gateRelease);
    b (shapeOn, ids::shapeOn);           b (shapeAmount, ids::shapeAmount);   b (shapeTarget, ids::shapeTarget);
    b (shapeTilt, ids::shapeTilt);       b (shapeDynamic, ids::shapeDynamic);
    b (essOn, ids::essOn);               b (essAmount, ids::essAmount);       b (essIntensity, ids::essIntensity);
    b (essLow, ids::essLow);             b (essHigh, ids::essHigh);           b (essListen, ids::essListen);
    b (eqOn, ids::eqOn);                 b (eqScale, ids::eqScale);           b (eqOutput, ids::eqOutput);
    for (int i = 0; i < eqband::count; ++i)
    {
        auto& d = bands[(size_t) i];
        b (d.on, ids::eq (i, "on"));     b (d.freq, ids::eq (i, "freq"));     b (d.gain, ids::eq (i, "gain"));
        b (d.q, ids::eq (i, "q"));
        if (eqband::isCut (i)) b (d.slope, ids::eq (i, "slope"));
    }
    b (compOn, ids::compOn);             b (compType, ids::compType);
    b (compAttack, ids::compAttack);     b (compRelease, ids::compRelease);   b (compListenCut, ids::compListenCut);
    b (compTube, ids::compTube);         b (compMix, ids::compMix);
    b (optoAmount, ids::optoAmount);     b (optoMode, ids::optoMode);         b (optoOutput, ids::optoOutput);
    b (fetAmount, ids::fetAmount);       b (fetRatio, ids::fetRatio);         b (fetOutput, ids::fetOutput);
    b (multiAmount, ids::multiAmount);   b (multiPreset, ids::multiPreset);   b (multiOutput, ids::multiOutput);
    b (satOn, ids::satOn);               b (satType, ids::satType);           b (satMix, ids::satMix);
    b (satDrive, ids::satDrive);         b (satLowCut, ids::satLowCut);       b (satOutput, ids::satOutput);

    b (mainMute, ids::mainMute);         b (mainLevel, ids::mainLevel);       b (harmLevel, ids::harmLevel);
    b (harmWidth, ids::harmWidth);       b (harmRndPitch, ids::harmRndPitch); b (harmRndTime, ids::harmRndTime);
    b (harmLowCut, ids::harmLowCut);     b (harmHighCut, ids::harmHighCut);   b (harmSnap, ids::harmSnap);
    b (midiOn, ids::midiOn);             b (midiHold, ids::midiHold);         b (midiUnison, ids::midiUnison);
    b (midiVoices, ids::midiVoices);     b (midiSpread, ids::midiSpread);
    for (int v = 0; v < limits::numVoices; ++v)
    {
        auto& d = voices[(size_t) v];
        b (d.on, ids::voice (v, "on"));         b (d.interval, ids::voice (v, "interval")); b (d.octave, ids::voice (v, "octave"));
        b (d.level, ids::voice (v, "level"));   b (d.pan, ids::voice (v, "pan"));           b (d.formant, ids::voice (v, "formant"));
    }

    b (dlyOn, ids::delayOn);             b (dlyType, ids::delayType);         b (dlySync, ids::delaySync);
    b (dlyTime, ids::delayTime);         b (dlyNote, ids::delayNote);         b (dlySyncR, ids::delaySyncR);
    b (dlyTimeR, ids::delayTimeR);       b (dlyNoteR, ids::delayNoteR);       b (dlyFeedback, ids::delayFeedback);
    b (dlyMod, ids::delayMod);           b (dlyDrive, ids::delayDrive);       b (dlyWidth, ids::delayWidth);
    b (dlyPingPong, ids::delayPingPong); b (dlyTaps, ids::delayTaps);         b (dlyDiffusion, ids::delayDiffusion);
    b (dlyLow, ids::delayLowCut);        b (dlyHigh, ids::delayHighCut);      b (dlyMain, ids::delayMain);
    b (dlyHarm, ids::delayHarm);         b (dlyDuck, ids::delayDuck);
    b (dlyRoom, ids::delayToReverb);
    b (revOn, ids::reverbOn);            b (revType, ids::reverbType);        b (revPre, ids::reverbPreDelay);
    b (revDecay, ids::reverbDecay);      b (revSize, ids::reverbSize);        b (revLow, ids::reverbLowCut);
    b (revWidth, ids::reverbWidth);
    b (revHigh, ids::reverbHighCut);     b (revMain, ids::reverbMain);        b (revHarm, ids::reverbHarm);
    b (revDuck, ids::reverbDuck);
    b (modOn, ids::modOn);               b (modType, ids::modType);           b (modSync, ids::modSync);
    b (modRate, ids::modRate);           b (modNote, ids::modNote);           b (modDepth, ids::modDepth);
    b (modWidth, ids::modWidth);         b (modManual, ids::modManual);       b (modMain, ids::modMain);
    b (modHarm, ids::modHarm);           b (modRoom, ids::modToReverb);       b (modLow, ids::modLowCut);          b (modHigh, ids::modHighCut);
    b (dblOn, ids::doublerOn);           b (dblSpread, ids::doublerSpread);   b (dblLevel, ids::doublerLevel);
    b (dblDetune, ids::doublerDetune);   b (dblTiming, ids::doublerTiming);   b (dblTimbre, ids::doublerTimbre);
    b (dblLow, ids::doublerLowCut);      b (dblHigh, ids::doublerHighCut);    b (dblRoom, ids::doublerToReverb);
}

//==============================================================================
StVoxProcessor::StVoxProcessor()
    : ProcessorBase (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                      .withOutput ("Output", juce::AudioChannelSet::stereo(), true),
                     createParameterLayout())
{
    refs.bind (apvts);
    registerFactoryPresets (presets);
    style::applyTheme();                         // the family's graphite, warm white and purple
    st::Knob::setDoubleClickEntersValue (true);  // double-click types a value, Cmd-click resets
    ab.keepParameters = getSessionParameters();
    ab.keepParameters.addArray (lockParameters (Lock::inputMode));
    ab.keepParameters.addArray (lockParameters (Lock::monitoring));
    updateKeepParameters();
    for (auto& id : { ids::inputMode, ids::monitoring, ids::tuneOn, ids::correctionOn }) apvts.addParameterListener (id, this);
    engine.inputMeter = &inputMeter;
    engine.preAnalyzer = &preAnalyzer;
    engine.postAnalyzer = &postAnalyzer;
    startTimerHz (10);
}

StVoxProcessor::~StVoxProcessor()
{
    unregisterInstance();
    stopTimer();
    for (auto& id : { ids::inputMode, ids::monitoring, ids::tuneOn, ids::correctionOn }) apvts.removeParameterListener (id, this);
    cancelPendingUpdate();
}

bool StVoxProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    return (in == mono && (out == mono || out == stereo)) || (in == stereo && out == stereo);
}

double StVoxProcessor::getTailLengthSeconds() const
{
    double tail = 0.1;
    if (refs.effectsOn.getBool())
    {
        if (refs.revOn.getBool()) tail = juce::jmax (tail, (double) refs.revDecay.get() + refs.revPre.get() * 0.001);
        if (refs.dlyOn.getBool()) tail = juce::jmax (tail, 4.0);
    }
    return tail;
}

//==============================================================================
bool StVoxProcessor::isLocked (Lock l) const
{
    return (((int) uiState.getProperty (kLocks, defaultLocks)) >> (int) l) & 1;
}

void StVoxProcessor::setLocked (Lock l, bool locked)
{
    const int now = (int) uiState.getProperty (kLocks, defaultLocks);
    const int bit = 1 << (int) l;
    uiState.setProperty (kLocks, locked ? now | bit : now & ~bit, nullptr);
    updateKeepParameters();
}

void StVoxProcessor::updateKeepParameters()
{
    auto keep = getSessionParameters();
    for (int l = 0; l < (int) Lock::count; ++l)
        if (isLocked ((Lock) l)) keep.addArray (lockParameters ((Lock) l));
    presets.keepParameters = keep;
}

void StVoxProcessor::restoreShapeProfile()
{
    const auto values = juce::StringArray::fromTokens (uiState.getProperty (kProfile).toString(), " ", {});
    if (values.size() != shapebands::count) { engine.shape.clearMeasured(); return; }
    ShapeCurve c;
    for (int b = 0; b < shapebands::count; ++b) c[(size_t) b] = juce::jlimit (-120.0f, 0.0f, values[b].getFloatValue());
    engine.shape.setMeasured (c);
}

void StVoxProcessor::clearShapeAnalysis()
{
    engine.shape.cancelAnalysis();
    engine.shape.clearMeasured();
    uiState.removeProperty (kProfile, nullptr);
}

void StVoxProcessor::storeShapeAnalysis()
{
    if (! engine.shape.takeFinished()) return;
    juce::StringArray values;
    for (auto v : engine.shape.measured()) values.add (juce::String (v, 2));
    uiState.setProperty (kProfile, values.joinIntoString (" "), nullptr);
}

void StVoxProcessor::startKeyDetection()
{
    keyOutcome = KeyFinder::Outcome::none;
    engine.tune.keyFinder.start();
}

void StVoxProcessor::storeDetectedKey()
{
    const auto outcome = engine.tune.keyFinder.takeOutcome();
    if (outcome == KeyFinder::Outcome::none) return;
    keyOutcome = outcome;
    if (outcome == KeyFinder::Outcome::found) applyKey (getKeyFinder().getAnswers()[0]);
}

void StVoxProcessor::applyKey (const KeyFinder::Key& key)
{
    if (! key.isValid() || (refs.root.getInt() == key.root && getScale() == key.scale)) return;
    undoManager.beginNewTransaction ("Key: " + key.text());
    for (auto& [id, value] : { std::pair<juce::String, int> { ids::root, key.root }, { ids::scale, (int) key.scale } })
    {
        auto& p = param (id);
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.convertTo0to1 ((float) value));
        p.endChangeGesture();
    }
}

void StVoxProcessor::applyVoicing (int index)
{
    const auto& all = getVoicings();
    if (! juce::isPositiveAndBelow (index, (int) all.size())) return;
    const auto& voicing = all[(size_t) index];
    undoManager.beginNewTransaction ("Voicing: " + juce::String (voicing.name));
    auto set = [this] (const juce::String& id, float value)
    {
        auto& p = param (id);
        p.beginChangeGesture();
        p.setValueNotifyingHost (p.convertTo0to1 (value));
        p.endChangeGesture();
    };
    for (int v = 0; v < limits::numVoices; ++v)
    {
        const auto& pair = voicing.pairs[(size_t) (v / 2)];
        set (ids::voice (v, "on"), pair.on ? 1.0f : 0.0f);
        if (! pair.on) continue;
        set (ids::voice (v, "interval"), (float) pair.steps);
        set (ids::voice (v, "octave"), (float) pair.octave);
    }
}

void StVoxProcessor::setModuleOrder (const ModuleOrder& order)
{
    const int number = order.toNumber();
    if (number == refs.order.getInt()) return;
    undoManager.beginNewTransaction ("Module order");
    auto& p = param (ids::moduleOrder);
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.convertTo0to1 ((float) number));
    p.endChangeGesture();
}

std::vector<StVoxProcessor*> StVoxProcessor::getAllInstances()
{
    std::vector<StVoxProcessor*> all;
    for (auto* p : st::InstanceRegistry::get().getInstances())
        if (auto* vox = dynamic_cast<StVoxProcessor*> (p)) all.push_back (vox);
    return all;
}

int StVoxProcessor::copyToAllInstances (Lock group)
{
    int followed = 0;
    for (auto* other : getAllInstances())
    {
        if (other == this) continue;
        ++followed;
        other->undoManager.beginNewTransaction (juce::String (lockName (group)) + " from " + getInstanceLabel());
        for (const auto& id : lockParameters (group))
        {
            auto& from = param (id);
            auto& to = other->param (id);
            if (juce::exactlyEqual (from.getValue(), to.getValue())) continue;
            to.beginChangeGesture();
            to.setValueNotifyingHost (from.getValue());
            to.endChangeGesture();
        }
    }
    return followed;
}

void StVoxProcessor::stateRestored()
{
    updateKeepParameters();
    restoreShapeProfile();
    applyPendingChanges();
}

//==============================================================================
Engine::Routing StVoxProcessor::wantedRouting() const noexcept
{
    Engine::Routing r;
    r.mixing = isMixing();
    r.stereo = isStereoMode();
    r.tune = refs.tuneOn.getBool() && refs.correctionOn.getBool();
    return r;
}

void StVoxProcessor::applyPendingChanges()
{
    if (! prepared.load (std::memory_order_acquire)) return;
    if (const auto r = wantedRouting(); ! (r == engine.getRouting()))
    {
        suspendProcessing (true);
        engine.setRouting (r);
        suspendProcessing (false);
    }
    setLatencySamples (engine.getLatencySamples());
}

ScaleMask StVoxProcessor::getScaleMask() const noexcept
{
    int custom = 0;
    for (int i = 0; i < 12; ++i) if (refs.notes[(size_t) i].getBool()) custom |= 1 << i;
    return makeScaleMask (getScale(), refs.root.getInt(), (ScaleMask) custom);
}

EngineSettings StVoxProcessor::readSettings() const noexcept
{
    EngineSettings s;
    const auto pct = [] (const st::params::Ref& r) { return r.get() * 0.01f; };
    const auto mask = getScaleMask();
    const bool corr = refs.correctionOn.getBool(), fx = refs.effectsOn.getBool();

    s.inputDb = refs.inGain.get();
    s.outputDb = refs.outGain.get();
    s.limiterOn = refs.limiterOn.getBool();
    s.limiterDb = refs.limiter.get();
    s.bypass = refs.bypass.getBool();

    s.tune.on = corr && refs.tuneOn.getBool();
    s.tune.retune = refs.tuneSpeed.get() >= 0.05f;
    s.tune.speed = pct (refs.tuneSpeed);
    s.tune.tolerance = pct (refs.tuneTolerance);
    s.tune.humanize = pct (refs.tuneHumanize);
    s.tune.shift = refs.tuneShift.getInt();
    s.tune.formant = refs.tuneFormant.get();
    s.tune.reference = refs.refPitch.get();
    s.tune.scale = getScale();
    s.tune.mask = mask;

    s.gate.on = corr && refs.gateOn.getBool();
    s.gate.openDb = refs.gateOpen.get();
    s.gate.closeDb = refs.gateClose.get();
    s.gate.holdMs = refs.gateHold.get();
    s.gate.depthDb = refs.gateDepth.get();
    s.gate.releaseMs = refs.gateRelease.get();

    s.shape.on = corr && refs.shapeOn.getBool();
    s.shape.amount = pct (refs.shapeAmount);
    s.shape.target = refs.shapeTarget.getInt();
    s.shape.tiltDb = refs.shapeTilt.get();
    s.shape.dynamics = pct (refs.shapeDynamic);

    s.ess.on = corr && refs.essOn.getBool();
    s.ess.amount = pct (refs.essAmount);
    s.ess.intensity = refs.essIntensity.getInt();
    s.ess.lowHz = refs.essLow.get();
    s.ess.highHz = refs.essHigh.get();
    s.ess.listen = refs.essListen.getBool();

    s.eq.on = corr && refs.eqOn.getBool();
    s.eq.scale = pct (refs.eqScale);
    s.eq.outputDb = refs.eqOutput.get();
    for (int b = 0; b < eqband::count; ++b)
    {
        const auto& r = refs.bands[(size_t) b];
        auto& d = s.eq.bands[(size_t) b];
        d.on = r.on.getBool();
        d.freq = r.freq.get();
        d.gainDb = r.gain.get();
        d.q = r.q.get();
        d.slope = eqband::isCut (b) ? r.slope.getInt() : 1;
    }

    s.comp.on = corr && refs.compOn.getBool();
    s.comp.type = (CompType) juce::jlimit (0, 2, refs.compType.getInt());
    s.comp.limit = refs.optoMode.getInt() == 1;
    s.comp.ratio = refs.fetRatio.getInt();
    s.comp.mode = refs.multiPreset.getInt();
    s.comp.attack = pct (refs.compAttack);
    s.comp.release = pct (refs.compRelease);
    s.comp.detectorCutHz = refs.compListenCut.get();
    s.comp.mix = pct (refs.compMix);
    switch (s.comp.type)
    {
        case CompType::opto:  s.comp.amount = pct (refs.optoAmount);  s.comp.outputDb = refs.optoOutput.get(); break;
        case CompType::fet:   s.comp.amount = pct (refs.fetAmount);   s.comp.outputDb = refs.fetOutput.get();   break;
        case CompType::multi: s.comp.amount = pct (refs.multiAmount); s.comp.outputDb = refs.multiOutput.get(); break;
    }

    s.sat.on = corr && refs.satOn.getBool();
    s.sat.type = (SatType) juce::jlimit (0, 2, refs.satType.getInt());
    s.sat.mix = pct (refs.satMix);
    s.sat.drive = pct (refs.satDrive);
    s.sat.lowCut = refs.satLowCut.get();
    s.sat.outputDb = refs.satOutput.get();
    s.sat.tube = s.comp.on ? pct (refs.compTube) : 0.0f;
    s.order = refs.order.getInt();

    auto& h = s.harmonies;
    h.on = refs.harmoniesOn.getBool();
    h.level = levelGain (refs.harmLevel.get());
    h.width = pct (refs.harmWidth);
    h.randomPitch = pct (refs.harmRndPitch);
    h.randomTime = pct (refs.harmRndTime);
    h.lowCut = refs.harmLowCut.get();
    h.highCut = refs.harmHighCut.get();
    h.snap = refs.harmSnap.getBool();
    h.midi = refs.midiOn.getBool();
    h.hold = refs.midiHold.getBool();
    h.unison = refs.midiUnison.getBool();
    h.unisonVoices = 2 << juce::jlimit (0, 2, refs.midiVoices.getInt());
    h.spread = refs.midiSpread.get();
    h.formants = isMixing();
    h.scale = s.tune.scale;
    h.mask = mask;
    for (int v = 0; v < limits::numVoices; ++v)
    {
        const auto& r = refs.voices[(size_t) v];
        auto& d = h.voices[(size_t) v];
        d.on = r.on.getBool();
        d.interval = r.interval.getInt();
        d.octave = r.octave.getInt();
        d.gain = levelGain (r.level.get());
        d.pan = pct (r.pan);
        d.formant = r.formant.get();
    }
    // the lead's fader belongs to the harmonies' mixer: with that section off the lead plays at its own level
    s.mainGain = ! h.on ? 1.0f : refs.mainMute.getBool() ? 0.0f : levelGain (refs.mainLevel.get());

    const double quarter = 60.0 / juce::jlimit (20.0, 400.0, bpm.load (std::memory_order_relaxed));
    const auto& values = getNoteValues();
    const auto seconds = [&] (const st::params::Ref& sync, const st::params::Ref& note, const st::params::Ref& ms)
    {
        if (! sync.getBool()) return ms.get() * 0.001f;
        double t = quarter * values[(size_t) juce::jlimit (0, (int) values.size() - 1, note.getInt())].quarters;
        while (t > VocalDelay::kMaxSeconds) t *= 0.5;         // stays musical
        return (float) t;
    };
    s.delay.on = fx && refs.dlyOn.getBool();
    s.delay.type = (DelayType) juce::jlimit (0, 3, refs.dlyType.getInt());
    s.delay.secondsL = seconds (refs.dlySync, refs.dlyNote, refs.dlyTime);
    s.delay.secondsR = seconds (refs.dlySyncR, refs.dlyNoteR, refs.dlyTimeR);
    s.delay.feedback = pct (refs.dlyFeedback);
    s.delay.mod = pct (refs.dlyMod);
    s.delay.drive = pct (refs.dlyDrive);
    s.delay.width = pct (refs.dlyWidth);
    s.delay.pingPong = refs.dlyPingPong.getBool();
    s.delay.taps = refs.dlyTaps.getInt();
    const bool smears = s.delay.type == DelayType::multitap || s.delay.type == DelayType::dual;
    s.delay.diffusion = smears ? pct (refs.dlyDiffusion) : 0.0f;
    s.delay.lowCut = refs.dlyLow.get();
    s.delay.highCut = refs.dlyHigh.get();
    s.delaySend = { pct (refs.dlyMain), pct (refs.dlyHarm), pct (refs.dlyDuck), pct (refs.dlyRoom) };

    s.reverb.on = fx && refs.revOn.getBool();
    s.reverb.type = (ReverbType) juce::jlimit (0, 2, refs.revType.getInt());
    s.reverb.preDelayMs = refs.revPre.get();
    s.reverb.decay = refs.revDecay.get();
    s.reverb.size = pct (refs.revSize);
    s.reverb.width = pct (refs.revWidth);
    s.reverb.lowCut = refs.revLow.get();
    s.reverb.highCut = refs.revHigh.get();
    s.reverbSend = { pct (refs.revMain), pct (refs.revHarm), pct (refs.revDuck), 0.0f };

    s.mod.on = fx && refs.modOn.getBool();
    s.mod.type = (ModType) juce::jlimit (0, 2, refs.modType.getInt());
    s.mod.hz = refs.modSync.getBool() ? (float) (1.0 / (quarter * values[(size_t) juce::jlimit (0, (int) values.size() - 1, refs.modNote.getInt())].quarters))
                                      : refs.modRate.get();
    s.mod.depth = pct (refs.modDepth);
    s.mod.width = pct (refs.modWidth);
    s.mod.manual = pct (refs.modManual);
    s.mod.lowCut = refs.modLow.get();
    s.mod.highCut = refs.modHigh.get();
    s.modSend = { pct (refs.modMain), pct (refs.modHarm), 0.0f, pct (refs.modRoom) };

    s.doubler.on = fx && refs.dblOn.getBool();
    s.doubler.spread = pct (refs.dblSpread);
    s.doubler.detune = refs.dblDetune.get();
    s.doubler.timingMs = refs.dblTiming.get();
    s.doubler.timbre = pct (refs.dblTimbre);
    s.doubler.lowCut = refs.dblLow.get();
    s.doubler.highCut = refs.dblHigh.get();
    s.doubler.gain = levelGain (refs.dblLevel.get());
    s.doublerToReverb = pct (refs.dblRoom);
    return s;
}

//==============================================================================
void StVoxProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    juce::ignoreUnused (samplesPerBlock);
    prepareShell (sampleRate);
    engine.prepare (sampleRate, kChunk, wantedRouting());
    settingsValid = false;
    wasPlaying = false;
    prepared.store (true, std::memory_order_release);
    setLatencySamples (engine.getLatencySamples());
}

void StVoxProcessor::handleMidi (const juce::MidiMessage& m) noexcept
{
    auto& h = engine.harmonizer;
    if (m.isNoteOn()) h.noteOn (m.getNoteNumber());
    else if (m.isNoteOff()) h.noteOff (m.getNoteNumber());
    else if (m.isAllNotesOff() || m.isAllSoundOff()) h.allNotesOff();
}

void StVoxProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    st::dsp::FastNoDenormals noDenormals;
    if (! prepared.load (std::memory_order_acquire))
    {
        buffer.clear();
        midi.clear();
        return;
    }
    const int total = buffer.getNumSamples();
    const int ins = getMainBusNumInputChannels(), outs = getMainBusNumOutputChannels();
    if (total <= 0 || buffer.getNumChannels() == 0 || ins == 0 || outs == 0)
    {
        midi.clear();
        return;
    }

    // Fast SIMD check: sanitize non-finite input samples only if any exist (prevents IIR NaN latch)
    {
        const int inCh = juce::jmin (2, ins, buffer.getNumChannels());
        using namespace st::dsp;
        const Float4 maxV = four (std::numeric_limits<float>::max());
        for (int c = 0; c < inCh; ++c)
        {
            float* p = buffer.getWritePointer (c);
            Float4 acc = four (0.0f);
            int i = 0;
            for (; i + 4 <= total; i += 4) acc = acc + load4 (p + i);
            bool bad = ! (std::abs (lane (acc, 0) + lane (acc, 1) + lane (acc, 2) + lane (acc, 3)) <= std::numeric_limits<float>::max());
            for (; ! bad && i < total; ++i)
                if (! (std::abs (p[i]) <= std::numeric_limits<float>::max())) bad = true;
            if (bad)
            {
                int j = 0;
                for (; j + 4 <= total; j += 4)
                {
                    const Float4 v = load4 (p + j);
                    store4 (p + j, ifLarger (magnitude (v), maxV, four (0.0f), ifLarger (maxV, magnitude (v) * four (0.0f), v, four (0.0f))));
                }
                for (; j < total; ++j)
                    if (! (std::abs (p[j]) <= std::numeric_limits<float>::max())) p[j] = 0.0f;
            }
        }
    }

    bool playing = false;
    if (auto* head = getPlayHead())
        if (const auto position = head->getPosition())
        {
            if (const auto b = position->getBpm(); b.hasValue() && *b > 0.0) bpm.store (*b, std::memory_order_relaxed);
            playing = position->getIsPlaying();
        }

    const double curBpm = bpm.load (std::memory_order_relaxed);
    if (! settingsValid || watcher.take() || ! juce::exactlyEqual (curBpm, cachedBpm))
    {
        cachedSettings = readSettings();
        cachedBpm = curBpm;
        settingsValid = true;
    }
    if (wasPlaying && ! playing) engine.harmonizer.playbackStopped (cachedSettings.harmonies);
    wasPlaying = playing;

    const bool stereoOut = outs > 1 && buffer.getNumChannels() > 1;
    const bool stereoIn  = ins > 1 && buffer.getNumChannels() > 1;
    auto event = midi.cbegin();
    for (int start = 0; start < total; start += kChunk)
    {
        const int n = juce::jmin (kChunk, total - start);
        for (; event != midi.cend() && (*event).samplePosition < start + n; ++event) handleMidi ((*event).getMessage());
        if (start > 0 && watcher.take()) cachedSettings = readSettings();

        if (stereoOut)
        {
            float* l = buffer.getWritePointer (0, start);
            float* r = buffer.getWritePointer (1, start);
            if (! stereoIn) std::copy_n (l, n, r);
            engine.process (l, r, n, cachedSettings);
        }
        else
        {
            float l[kChunk], r[kChunk];
            const float* in0 = buffer.getReadPointer (0, start);
            std::copy_n (in0, n, l);
            std::copy_n (stereoIn ? buffer.getReadPointer (1, start) : in0, n, r);
            engine.process (l, r, n, cachedSettings);
            float* out0 = buffer.getWritePointer (0, start);
            for (int i = 0; i < n; ++i) out0[i] = 0.5f * (l[i] + r[i]);
        }
    }
    for (; event != midi.cend(); ++event) handleMidi ((*event).getMessage());
    midi.clear();

    const int channels = juce::jmin (2, outs, buffer.getNumChannels());
    outputMeter.push (buffer.getArrayOfReadPointers(), channels, total);
}

//==============================================================================
juce::AudioProcessorEditor* StVoxProcessor::createEditor() { return new StVoxEditor (*this); }

std::unique_ptr<juce::Component> StVoxProcessor::createStripView() { return std::make_unique<StripView> (*this); }
int StVoxProcessor::getStripWidth (int height) const { return st::CardView::widthFor (height, 1.1f, 6); }

st::InstanceRegistry::Card StVoxProcessor::getCard() const
{
    return { "Vox", "M2 12.5H6M7 7.5H11M12 4.5H16M6 12.5L7 7.5M11 7.5L12 4.5", "vocal tune pitch " + getRootNames()[refs.root.getInt()] + " " + getScaleNames()[(int) getScale()] };
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StVoxProcessor(); }
