#pragma once
#include <st_shell/st_shell.h>
#include "Scales.h"

namespace stvox
{

/** Parameter IDs. Permanent: never rename them after a release (sessions and presets depend on them). */
namespace ids
{
    // Global (footer)
    inline const juce::String inputGain   = "in_gain";
    inline const juce::String inputMode   = "in_mode";        // Mono, Stereo
    inline const juce::String monitoring  = "monitoring";     // Tracking, Mixing
    inline const juce::String refPitch    = "ref_pitch";      // Hz of A4
    inline const juce::String root        = "root";
    inline const juce::String scale       = "scale";
    inline const juce::String limiterOn   = "lim_on";
    inline const juce::String limiter     = "lim_ceiling";
    inline const juce::String outputGain  = "out_gain";
    inline const juce::String bypass      = "bypass";
    /** Custom scale: one switch per pitch class ("note0" = C). */
    inline juce::String customNote (int pitchClass) { return "note" + juce::String (pitchClass); }

    // Sections
    inline const juce::String correctionOn = "corr_on";
    inline const juce::String harmoniesOn  = "harm_on";
    inline const juce::String effectsOn    = "fx_on";
    /** The order of the correction modules behind Tune, as one number (see ModuleOrder). */
    inline const juce::String moduleOrder  = "corr_order";

    // Correction: Tune
    inline const juce::String tuneOn        = "tune_on";
    inline const juce::String tuneSpeed     = "tune_speed";
    inline const juce::String tuneTolerance = "tune_tolerance";
    inline const juce::String tuneHumanize  = "tune_humanize";
    inline const juce::String tuneShift     = "tune_shift";
    inline const juce::String tuneFormant   = "tune_formant";
    // Gate
    inline const juce::String gateOn    = "gate_on";
    inline const juce::String gateOpen  = "gate_open";
    inline const juce::String gateClose = "gate_close";
    inline const juce::String gateHold  = "gate_hold";
    inline const juce::String gateDepth = "gate_depth";
    inline const juce::String gateRelease = "gate_release";
    // Shape (automatic EQ)
    inline const juce::String shapeOn      = "shape_on";
    inline const juce::String shapeAmount  = "shape_amount";
    inline const juce::String shapeTarget  = "shape_target";
    inline const juce::String shapeTilt    = "shape_tilt";
    inline const juce::String shapeDynamic = "shape_dynamic";
    // De-esser
    inline const juce::String essOn        = "ess_on";
    inline const juce::String essAmount    = "ess_amount";
    inline const juce::String essIntensity = "ess_intensity";
    inline const juce::String essLow       = "ess_low";
    inline const juce::String essHigh      = "ess_high";
    inline const juce::String essLink      = "ess_link";
    inline const juce::String essListen    = "ess_listen";
    // EQ
    inline const juce::String eqOn     = "eq_on";
    inline const juce::String eqScale  = "eq_scale";
    inline const juce::String eqOutput = "eq_output";
    inline juce::String eq (int band, const juce::String& suffix) { return "eq" + juce::String (band + 1) + "_" + suffix; }   // on, freq, gain, q, slope
    // Compressor (each type keeps its own amount and output)
    inline const juce::String compOn        = "comp_on";
    inline const juce::String compType      = "comp_type";
    inline const juce::String compAttack    = "comp_attack";
    inline const juce::String compRelease   = "comp_release";
    inline const juce::String compListenCut = "comp_detector_cut";
    inline const juce::String compTube      = "comp_tube";
    inline const juce::String compMix       = "comp_mix";
    inline const juce::String optoAmount    = "opto_amount";
    inline const juce::String optoMode      = "opto_mode";
    inline const juce::String optoOutput    = "opto_output";
    inline const juce::String fetAmount     = "fet_amount";
    inline const juce::String fetRatio      = "fet_ratio";
    inline const juce::String fetOutput     = "fet_output";
    inline const juce::String multiAmount   = "multi_amount";
    inline const juce::String multiPreset   = "multi_preset";
    inline const juce::String multiOutput   = "multi_output";
    // Saturation
    inline const juce::String satOn     = "sat_on";
    inline const juce::String satType   = "sat_type";
    inline const juce::String satMix    = "sat_mix";
    inline const juce::String satDrive  = "sat_drive";
    inline const juce::String satLowCut = "sat_low_cut";
    inline const juce::String satOutput = "sat_output";

    // Harmonies
    inline const juce::String mainMute     = "main_mute";
    inline const juce::String mainLevel    = "main_level";
    inline const juce::String harmLevel    = "harm_level";
    inline const juce::String harmWidth    = "harm_width";
    inline const juce::String harmRndPitch = "harm_rnd_pitch";
    inline const juce::String harmRndTime  = "harm_rnd_time";
    inline const juce::String harmLowCut   = "harm_low_cut";
    inline const juce::String harmHighCut  = "harm_high_cut";
    inline const juce::String harmSnap     = "harm_snap";
    inline const juce::String midiOn       = "midi_on";
    inline const juce::String midiHold     = "midi_hold";
    inline const juce::String midiUnison   = "midi_unison";
    inline const juce::String midiVoices   = "midi_voices";   // 2, 4, 8 voices per note
    inline const juce::String midiSpread   = "midi_spread";
    /** Voices 0..7: pair = voice / 2, left = even, right = odd. Suffixes: on, interval, octave, level, pan, formant. */
    inline juce::String voice (int v, const juce::String& suffix) { return "v" + juce::String (v + 1) + "_" + suffix; }
    inline juce::String pairLink (int pair) { return "pair" + juce::String (pair + 1) + "_link"; }

    // Effects: Delay
    inline const juce::String delayOn        = "dly_on";
    inline const juce::String delayType      = "dly_type";
    inline const juce::String delaySync      = "dly_sync";
    inline const juce::String delayTime      = "dly_time";
    inline const juce::String delayNote      = "dly_note";
    inline const juce::String delaySyncR     = "dly_sync_r";
    inline const juce::String delayTimeR     = "dly_time_r";
    inline const juce::String delayNoteR     = "dly_note_r";
    inline const juce::String delayFeedback  = "dly_feedback";
    inline const juce::String delayMod       = "dly_mod";
    inline const juce::String delayDrive     = "dly_drive";
    inline const juce::String delayWidth     = "dly_width";
    inline const juce::String delayPingPong  = "dly_pingpong";
    inline const juce::String delayTaps      = "dly_taps";
    inline const juce::String delayDiffusion = "dly_diffusion";
    inline const juce::String delayLowCut    = "dly_low_cut";
    inline const juce::String delayHighCut   = "dly_high_cut";
    inline const juce::String delayMain      = "dly_main";
    inline const juce::String delayHarm      = "dly_harm";
    inline const juce::String delayDuck      = "dly_duck";
    inline const juce::String delayToReverb  = "dly_to_reverb";
    // Reverb
    inline const juce::String reverbOn       = "rev_on";
    inline const juce::String reverbType     = "rev_type";
    inline const juce::String reverbPreDelay = "rev_predelay";
    inline const juce::String reverbDecay    = "rev_decay";
    inline const juce::String reverbSize     = "rev_size";
    inline const juce::String reverbWidth    = "rev_width";
    inline const juce::String reverbLowCut   = "rev_low_cut";
    inline const juce::String reverbHighCut  = "rev_high_cut";
    inline const juce::String reverbMain     = "rev_main";
    inline const juce::String reverbHarm     = "rev_harm";
    inline const juce::String reverbDuck     = "rev_duck";
    // Modulation
    inline const juce::String modOn     = "mod_on";
    inline const juce::String modType   = "mod_type";
    inline const juce::String modSync   = "mod_sync";
    inline const juce::String modRate   = "mod_rate";
    inline const juce::String modNote   = "mod_note";
    inline const juce::String modDepth  = "mod_depth";
    inline const juce::String modWidth  = "mod_width";
    inline const juce::String modManual = "mod_manual";
    inline const juce::String modMain   = "mod_main";
    inline const juce::String modHarm   = "mod_harm";
    inline const juce::String modToReverb = "mod_to_reverb";
    inline const juce::String modLowCut = "mod_lowcut";
    inline const juce::String modHighCut = "mod_highcut";
    // Doubler
    inline const juce::String doublerOn     = "dbl_on";
    inline const juce::String doublerSpread = "dbl_spread";
    inline const juce::String doublerDetune = "dbl_detune";
    inline const juce::String doublerTiming = "dbl_timing";
    inline const juce::String doublerTimbre = "dbl_timbre";
    inline const juce::String doublerLowCut = "dbl_lowcut";
    inline const juce::String doublerHighCut = "dbl_highcut";
    inline const juce::String doublerToReverb = "dbl_to_reverb";
    inline const juce::String doublerLevel  = "dbl_level";
}

//==============================================================================
enum class CompType { opto, fet, multi };
enum class SatType { tape, tube, digital };
enum class DelayType { analog, multitap, tape, dual };
enum class ReverbType { hall, plate, ambience };
enum class ModType { chorus, flanger, phaser };

/** The correction modules in their factory order. Tune always comes first: the harmonies are built from its pitch marks. */
enum class ModuleId { tune, gate, shape, deEsser, eq, compressor, saturation, count };

/** The order of the six modules behind Tune. One number from 0 to 719 stands for each arrangement (0 = factory order), so
    the order is a single parameter: it travels with presets, undo and A/B like any other setting. */
struct ModuleOrder
{
    static constexpr int movable = (int) ModuleId::count - 1, variants = 720;
    std::array<ModuleId, movable> modules { ModuleId::gate, ModuleId::shape, ModuleId::deEsser, ModuleId::eq, ModuleId::compressor, ModuleId::saturation };

    static ModuleOrder fromNumber (int) noexcept;
    int toNumber() const noexcept;
    /** Moves a module to a place (0 = right behind Tune); the others close up. */
    void move (ModuleId, int place) noexcept;
    int placeOf (ModuleId) const noexcept;
    juce::String toText() const;
};
const char* moduleName (ModuleId);

/** EQ bands, left to right. */
namespace eqband
{
    enum { lowCut, lowShelf, bell1, bell2, bell3, bell4, highShelf, highCut, count };
    juce::String name (int band);
    inline bool isCut (int b) noexcept { return b == lowCut || b == highCut; }
    st::dsp::EqShape shape (int band) noexcept;
    /** 6, 12, 24, 48 dB per octave -> filter order. */
    int orderForSlope (int slopeIndex) noexcept;
}

namespace limits
{
    constexpr int numVoices = 8, numPairs = 4;
    constexpr float gateOff = -90.0f;            // at this threshold the gate never closes
    constexpr float gateFull = 80.0f;            // at this depth a closed gate is silent
    constexpr float levelOff = -60.0f;           // voice / main / doubler levels: silence
    constexpr float refPitchMin = 420.0f, refPitchMax = 460.0f;
}

/** Note values for synced times: name and length in quarter notes. */
struct NoteValue { const char* name; float quarters; };
const std::vector<NoteValue>& getNoteValues();
juce::StringArray getNoteValueNames();

juce::StringArray getTargetNames();       // Shape's target curves (see dsp/Shape.h)

/** The amount / output parameter IDs of a compressor type. */
juce::String compAmountId (CompType);
juce::String compOutputId (CompType);

//==============================================================================
/** Global settings a preset can leave alone (locks). Locked groups keep their values when a preset loads. */
enum class Lock { input, inputMode, monitoring, key, limiter, output, harmonies, count };
const char* lockName (Lock);
juce::StringArray lockParameters (Lock);
/** Locked unless the user says otherwise: settings that describe the singer and the song, not the sound. */
constexpr int defaultLocks = (1 << (int) Lock::input) | (1 << (int) Lock::inputMode) | (1 << (int) Lock::monitoring) | (1 << (int) Lock::key);
/** Parameters that belong to the session, never to a preset or an A/B slot. */
juce::StringArray getSessionParameters();

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

} // namespace stvox
