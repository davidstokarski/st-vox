#include "FactoryPresets.h"
#include "Params.h"
#include "Scales.h"

namespace stvox
{

namespace
{
    using Values = std::vector<std::pair<juce::String, float>>;

    Values operator+ (Values a, const Values& b) { a.insert (a.end(), b.begin(), b.end()); return a; }

    // The building blocks. Amounts assume a voice that peaks around -10 to -6 dBFS.
    Values tune (float attack, float humanize = 0.0f, float tolerance = 0.0f)
    {
        return { { ids::tuneOn, 1.0f }, { ids::tuneSpeed, attack }, { ids::tuneHumanize, humanize }, { ids::tuneTolerance, tolerance } };
    }
    Values gate (float open, float close, float hold = 80.0f) { return { { ids::gateOpen, open }, { ids::gateClose, close }, { ids::gateHold, hold } }; }
    enum { balanced, airy, brightPop, forward, warm, intimate, broadcast, rap, vintage };         // ShapeTargets
    Values shape (int target, float amount, float dynamics) { return { { ids::shapeTarget, (float) target }, { ids::shapeAmount, amount }, { ids::shapeDynamic, dynamics } }; }
    Values deEss (float amount, int intensity = 1) { return { { ids::essAmount, amount }, { ids::essIntensity, (float) intensity } }; }
    Values lowCut (float hz, int slope = 2) { return { { ids::eq (0, "on"), 1.0f }, { ids::eq (0, "freq"), hz }, { ids::eq (0, "slope"), (float) slope } }; }
    Values highCut (float hz, int slope = 1) { return { { ids::eq (7, "on"), 1.0f }, { ids::eq (7, "freq"), hz }, { ids::eq (7, "slope"), (float) slope } }; }
    Values band (int number, float hz, float gain, float q = 0.0f)
    {
        Values v { { ids::eq (number - 1, "freq"), hz }, { ids::eq (number - 1, "gain"), gain } };
        if (q > 0.0f) v.emplace_back (ids::eq (number - 1, "q"), q);
        return v;
    }
    Values opto (float amount, float tube = 0.0f, float output = 0.0f) { return { { ids::compType, 0.0f }, { ids::optoAmount, amount }, { ids::compTube, tube }, { ids::optoOutput, output } }; }
    Values fet (float amount, int ratio = 0, float time = 50.0f, float output = 0.0f) { return { { ids::compType, 1.0f }, { ids::fetAmount, amount }, { ids::fetRatio, (float) ratio }, { ids::compAttack, time }, { ids::compRelease, time }, { ids::fetOutput, output } }; }
    Values multi (float amount, int mode = 1, float time = 50.0f, float output = 0.0f) { return { { ids::compType, 2.0f }, { ids::multiAmount, amount }, { ids::multiPreset, (float) mode }, { ids::compAttack, time }, { ids::compRelease, time }, { ids::multiOutput, output } }; }
    enum { tape, tube, digital };
    Values saturate (int type, float mix, float drive, float cut = 20.0f) { return { { ids::satType, (float) type }, { ids::satMix, mix }, { ids::satDrive, drive }, { ids::satLowCut, cut } }; }

    enum { analog, multitap, tapeEcho, dual };
    Values delay (int type, const char* note, float feedback, float lead, float harmonies, float duck = 0.0f)
    {
        Values v { { ids::delayOn, 1.0f }, { ids::delayType, (float) type }, { ids::delaySync, 1.0f }, { ids::delayNote, (float) juce::jmax (0, getNoteValueNames().indexOf (note)) },
                   { ids::delayFeedback, feedback }, { ids::delayMain, lead }, { ids::delayHarm, harmonies } };
        if (duck > 0.0f) v = v + Values { { ids::delayDuck, duck } };
        return v;
    }
    Values slap (float ms, float feedback, float lead) { return { { ids::delayOn, 1.0f }, { ids::delayType, (float) tapeEcho }, { ids::delaySync, 0.0f }, { ids::delayTime, ms }, { ids::delayFeedback, feedback }, { ids::delayMain, lead }, { ids::delayWidth, 20.0f } }; }
    enum { hall, plate, ambience };
    Values reverb (int type, float decay, float preDelay, float lead, float harmonies, float duck = 0.0f)
    {
        Values v { { ids::reverbOn, 1.0f }, { ids::reverbType, (float) type }, { ids::reverbDecay, decay }, { ids::reverbPreDelay, preDelay }, { ids::reverbMain, lead }, { ids::reverbHarm, harmonies } };
        if (duck > 0.0f) v = v + Values { { ids::reverbDuck, duck } };
        return v;
    }
    enum { chorus, flanger, phaser };
    Values modulation (int type, float rate, float depth, float lead, float harmonies) { return { { ids::modOn, 1.0f }, { ids::modType, (float) type }, { ids::modRate, rate }, { ids::modDepth, depth }, { ids::modMain, lead }, { ids::modHarm, harmonies } }; }
    Values doubler (float spread, float level) { return { { ids::doublerOn, 1.0f }, { ids::doublerSpread, spread }, { ids::doublerLevel, level } }; }

    /** One linked pair, panned left and right. */
    Values pair (int number, int interval, int octave, float level, float pan, float formant = 0.0f)
    {
        Values v;
        for (int i = 0; i < 2; ++i)
        {
            const int n = (number - 1) * 2 + i;
            v = v + Values { { ids::voice (n, "on"), 1.0f }, { ids::voice (n, "interval"), (float) interval }, { ids::voice (n, "octave"), (float) octave },
                             { ids::voice (n, "level"), level }, { ids::voice (n, "pan"), i == 0 ? -pan : pan }, { ids::voice (n, "formant"), formant } };
        }
        return v;
    }
    Values blend (float level, float lowHz, float highHz, float pitch = 25.0f, float time = 25.0f)
    {
        return { { ids::harmLevel, level }, { ids::harmLowCut, lowHz }, { ids::harmHighCut, highHz }, { ids::harmRndPitch, pitch }, { ids::harmRndTime, time } };
    }
    /** The order of the modules behind Tune. */
    Values order (std::initializer_list<ModuleId> first)
    {
        ModuleOrder o;
        int place = 0;
        for (auto m : first) o.move (m, place++);
        return { { ids::moduleOrder, (float) o.toNumber() } };
    }
    Values parallel (float mix) { return { { ids::compMix, mix } }; }
    Values delayIntoReverb (float amount) { return { { ids::delayToReverb, amount } }; }
    Values noLead() { return { { ids::mainMute, 1.0f } }; }   // (no global: on Linux the ids can come later than it)
}

/*  The global settings (input, key, monitoring) are locked by default and stay what they are, so no preset counts on a key:
    outside "Harmonies in Key" the intervals are fifths, fourths and octaves that fit in Chromatic too. Shape only starts to
    work once it has heard the voice; the presets choose its target. */
void registerFactoryPresets (st::PresetManager& pm)
{
    auto add = [&pm] (const char* name, const char* category, const Values& v) { pm.addFactoryPreset (name, category, v); };

    // "Init" comes from the shell
    add ("Clean Start", "Basics", gate (-54, -60) + lowCut (80) + deEss (30, 0) + opto (30, 0, 0.5f));
    add ("Tune Only", "Basics", tune (60, 30));
    add ("Broadcast Strip", "Basics", gate (-46, -52, 180) + shape (broadcast, 80, 30) + deEss (45) + lowCut (75) + band (3, 280, -2) + band (5, 3200, 1.5f) + multi (35, 1, 60, 2.5f));

    add ("Polished Pop", "Lead", tune (62, 35) + gate (-50, -56) + shape (brightPop, 80, 35) + deEss (50) + lowCut (95) + band (3, 320, -2) + band (6, 5500, 1.5f) + band (7, 11000, 3)
         + opto (45, 20, 2.5f) + saturate (tape, 25, 45, 200) + delay (analog, "1/4", 24, 10, 15, 60) + reverb (plate, 1.6f, 32, 12, 30, 45));
    add ("Upfront Rap", "Lead", tune (70, 20) + gate (-44, -50, 60) + shape (rap, 80, 45) + deEss (55) + lowCut (100, 3) + band (3, 300, -2.5f) + band (5, 2800, 2) + band (7, 10000, 2)
         + fet (48, 1, 65, 5) + saturate (tube, 22, 40, 150) + doubler (35, -18) + slap (95, 8, 8));
    add ("Hard Tuned Night", "Lead", tune (100) + gate (-46, -52) + shape (brightPop, 70, 40) + deEss (55) + lowCut (110) + band (3, 350, -2) + band (7, 10000, 3.5f) + fet (45, 0, 60, 4.5f) + saturate (digital, 10, 30, 400)
         + delay (dual, "1/8", 30, 14, 20, 55) + Values { { ids::delayNoteR, (float) juce::jmax (0, getNoteValueNames().indexOf ("1/4")) } } + reverb (hall, 2.8f, 40, 14, 35, 50) + doubler (60, -14));
    add ("Velvet Soul", "Lead", tune (40, 60, 15) + shape (warm, 70, 20) + deEss (40, 0) + lowCut (75) + band (2, 180, 1.5f) + band (4, 1100, -1) + band (7, 9000, 2) + opto (50, 40, 2) + saturate (tape, 35, 50)
         + reverb (plate, 2.2f, 38, 16, 35) + delay (tapeEcho, "1/8D", 20, 8, 15, 50));
    add ("Rock Grit", "Lead", gate (-42, -48) + shape (forward, 75, 30) + deEss (35) + lowCut (110) + band (3, 400, -2) + band (5, 2600, 2.5f) + fet (55, 1, 70, 3.5f) + saturate (tube, 40, 60, 180) + slap (120, 12, 14)
         + reverb (ambience, 0.7f, 8, 14, 20));
    add ("Intimate Whisper", "Lead", gate (-58, -64, 160) + shape (intimate, 70, 40) + deEss (60, 0) + lowCut (70) + band (3, 260, -2) + band (7, 12000, 2.5f) + multi (45, 2, 65, 4) + saturate (tape, 18, 35)
         + reverb (ambience, 0.5f, 5, 12, 20));
    add ("Open Ballad", "Lead", tune (45, 55) + shape (airy, 75, 25) + deEss (40) + lowCut (85) + band (3, 300, -1.5f) + band (7, 11000, 2.5f) + opto (40, 15, 2.2f) + reverb (hall, 3.4f, 55, 18, 40, 35) + delay (analog, "1/4", 28, 8, 20, 60));
    add ("Vintage Booth", "Lead", shape (vintage, 70, 15) + lowCut (110, 1) + band (4, 1300, 1.5f) + highCut (11000) + opto (55, 60, 1) + saturate (tape, 60, 65) + slap (135, 14, 12) + reverb (plate, 1.9f, 20, 14, 30));

    add ("Crushed and Clean", "Lead", tune (60, 35) + gate (-48, -54) + deEss (50) + lowCut (90) + band (3, 300, -2) + band (6, 6000, 1.5f) + fet (85, 2, 75, 4.3f) + parallel (45) + saturate (tape, 20, 40, 180)
         + reverb (plate, 1.3f, 28, 12, 25, 40));
    add ("Smooth then Shine", "Lead", order ({ ModuleId::gate, ModuleId::compressor, ModuleId::shape, ModuleId::eq, ModuleId::saturation, ModuleId::deEsser }) + tune (50, 45) + gate (-52, -58) + opto (45, 25, 4)
         + shape (airy, 75, 25) + lowCut (85) + band (3, 280, -1.5f) + band (7, 11000, 3.5f) + saturate (tube, 15, 35, 250) + deEss (50) + reverb (plate, 1.8f, 34, 13, 30));
    add ("Three of Me", "Lead", tune (60, 30) + gate (-48, -54) + deEss (50) + lowCut (95) + band (3, 320, -2) + opto (45, 15, 1.5f) + doubler (90, -9) + Values { { ids::doublerDetune, 14.0f }, { ids::doublerTiming, 24.0f }, { ids::doublerTimbre, 50.0f }, { ids::doublerToReverb, 25.0f } }
         + reverb (plate, 1.4f, 25, 8, 25));

    add ("Podcast Close-Up", "Spoken", gate (-48, -54, 250) + shape (broadcast, 90, 35) + deEss (45) + lowCut (70) + band (3, 250, -2) + band (5, 3500, 1.5f) + multi (40, 1, 60, 3) + saturate (tape, 12, 30));
    add ("Voice-Over", "Spoken", gate (-46, -52, 250) + shape (broadcast, 90, 25) + deEss (50) + lowCut (80) + band (2, 140, 1.5f) + band (5, 3800, 2) + fet (35, 0, 55, 2));

    add ("Octave Bed", "Harmonies", tune (60, 30) + pair (1, 0, -1, -8, 40, -1) + pair (2, 0, 1, -13, 80) + blend (0, 110, 9000) + opto (35) + reverb (plate, 1.8f, 25, 10, 35));
    add ("Wide Unison", "Harmonies", tune (60, 30) + pair (1, 0, 0, -9, 60, 0.8f) + pair (2, 0, 0, -10, 100, -0.8f) + blend (0, 160, 12000, 45, 50) + opto (35));
    add ("Fourths and Fifths", "Harmonies", tune (70, 20) + pair (1, 4, 0, -10, 55) + pair (2, -5, 0, -10, 85) + blend (0, 150, 10000) + opto (35) + reverb (hall, 2.4f, 35, 10, 35));
    add ("Low Shadow", "Harmonies", tune (65, 20) + pair (1, 0, -1, -7, 25, -2) + blend (0, 60, 5000, 10, 15) + fet (40, 0, 60, 4) + saturate (tube, 20, 40));
    add ("Dry Stack", "Harmonies", tune (70, 20) + pair (1, 0, 0, -8, 70, 0.5f) + pair (2, 4, 0, -11, 90) + pair (3, -5, 0, -11, 45) + pair (4, 0, -1, -10, 20, -1) + blend (0, 130, 11000, 35, 40) + fet (35, 0, 55, 2.5f));
    add ("Play the Keys", "Harmonies", tune (70, 20) + pair (1, 4, 0, -7, 35) + pair (2, 7, 0, -8, 65) + pair (3, -5, 0, -8, 90) + pair (4, 0, -1, -8, 15) + Values { { ids::midiOn, 1.0f } }
         + blend (0, 120, 11000) + opto (35) + reverb (hall, 2.6f, 30, 10, 35));

    add ("Thirds and Sixths", "Harmonies in Key", tune (65, 25) + pair (1, 2, 0, -9, 60) + pair (2, -5, 0, -10, 90) + blend (0, 140, 10000) + opto (35) + reverb (plate, 1.8f, 28, 10, 32));
    add ("Full Triad", "Harmonies in Key", tune (65, 25) + pair (1, 2, 0, -10, 45) + pair (2, 4, 0, -11, 75) + pair (3, 2, -1, -11, 100) + pair (4, 4, -1, -11, 25) + blend (0, 140, 9000, 35, 35) + opto (35)
         + reverb (hall, 2.4f, 32, 10, 38));
    add ("Gospel Seventh", "Harmonies in Key", tune (60, 35) + pair (1, 2, 0, -9, 45) + pair (2, 4, 0, -10, 70) + pair (3, 6, 0, -12, 95) + blend (0, 130, 12000, 40, 40) + opto (40, 25) + reverb (hall, 2.2f, 28, 12, 34));
    add ("Choir Loft", "Harmonies in Key", tune (55, 40) + pair (1, 2, 0, -8, 35, -0.8f) + pair (2, 4, 0, -8, 65, 0.8f) + pair (3, 7, 0, -11, 90, 1.2f) + pair (4, 0, -1, -9, 55, -1.2f)
         + blend (-1, 110, 8000, 60, 65) + reverb (hall, 5.5f, 45, 22, 60) + modulation (chorus, 0.4f, 45, 0, 35));

    add ("Quarter Throw", "Space", deEss (35, 0) + delay (analog, "1/4", 45, 24, 24, 70) + Values { { ids::delayPingPong, 1.0f }, { ids::delayWidth, 100.0f }, { ids::delayLowCut, 300.0f }, { ids::delayHighCut, 4200.0f } } + reverb (plate, 2.0f, 30, 10, 20, 50));
    add ("Plate and Slap", "Space", slap (110, 10, 16) + reverb (plate, 1.5f, 24, 20, 30) + Values { { ids::reverbLowCut, 320.0f } });
    add ("Endless Hall", "Space", reverb (hall, 12.0f, 60, 32, 50, 60) + Values { { ids::reverbLowCut, 260.0f }, { ids::reverbHighCut, 6500.0f } } + delay (multitap, "1/2", 35, 14, 20) + Values { { ids::delayDiffusion, 85.0f }, { ids::delayTaps, 5.0f } });
    add ("Echo into the Hall", "Space", delay (analog, "1/4D", 34, 26, 26, 55) + delayIntoReverb (70) + Values { { ids::delayLowCut, 260.0f }, { ids::delayHighCut, 4800.0f } } + reverb (hall, 4.2f, 20, 4, 20) + Values { { ids::reverbLowCut, 240.0f } });
    add ("Tape Trails", "Space", delay (tapeEcho, "1/8D", 58, 24, 24, 55) + Values { { ids::delayMod, 45.0f }, { ids::delayDrive, 50.0f }, { ids::delayHighCut, 3600.0f } } + reverb (ambience, 1.2f, 10, 14, 20));
    add ("Left Right Bounce", "Space", delay (dual, "1/8", 42, 22, 22, 45) + Values { { ids::delayNoteR, (float) juce::jmax (0, getNoteValueNames().indexOf ("1/8D")) } } + modulation (chorus, 0.5f, 40, 12, 30));

    add ("Robot Choir", "Creative", tune (100) + pair (1, 0, 0, -6, 50, 3) + pair (2, 0, -1, -7, 80, -3) + pair (3, 0, 1, -12, 100) + blend (0, 90, 14000, 0, 0) + fet (45, 1, 70) + saturate (digital, 25, 45, 200)
         + modulation (flanger, 0.12f, 60, 20, 40));
    add ("Machine Lead", "Creative", tune (100) + Values { { ids::tuneFormant, 1.0f } } + gate (-44, -50, 40) + lowCut (130) + fet (60, 1, 70, 5) + saturate (digital, 30, 50, 250) + modulation (flanger, 0.08f, 35, 30, 30) + slap (70, 12, 12) + delayIntoReverb (40) + reverb (ambience, 0.9f, 8, 8, 15));
    add ("Telephone", "Creative", gate (-40, -46, 40) + lowCut (450, 3) + highCut (3200, 3) + band (4, 1400, 5, 1.2f) + fet (65, 2, 70, 3.5f) + saturate (digital, 45, 60));
    add ("Deep Double", "Creative", tune (80) + Values { { ids::tuneFormant, -2.5f } } + pair (1, 0, -1, -4, 30, -4) + blend (0, 20, 4500, 10, 10) + fet (45, 0, 60, 5) + saturate (tube, 35, 55) + reverb (hall, 3.2f, 20, 14, 30));
    add ("Phased Dream", "Creative", tune (75, 20) + opto (40, 20) + modulation (phaser, 0.18f, 70, 45, 50) + delay (tapeEcho, "1/4", 45, 18, 25, 40) + reverb (hall, 6.0f, 40, 24, 45) + doubler (80, -12));
    add ("Sung by Nobody", "Creative", noLead() + tune (70, 10) + pair (1, 0, 0, -3, 45, 2) + pair (2, 4, 0, -7, 80, 1) + pair (3, 0, -1, -6, 20, -2) + blend (-1.5f, 90, 9000, 50, 45) + reverb (hall, 4.5f, 35, 0, 45) + modulation (chorus, 0.5f, 50, 0, 40));
}

} // namespace stvox
