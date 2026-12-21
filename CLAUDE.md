# ST Vox — guide for agents

ST Vox is the vocal chain of the ST family: seven correction modules, eight harmony voices and four effects in one
window, with fixed latency per routing. Built on the shared module in `../st-shell`
(https://github.com/davidstokarski/st-shell). Read the shell docs first:

- `../st-shell/CLAUDE.md`: non-negotiables (design, real-time safety, native menus, verification)
- `../st-shell/docs/DESIGN.md`, `../st-shell/docs/ARCHITECTURE.md`, `../st-shell/docs/EXAMPLES.md`
- `../st-sat` is the reference plugin; `../st-master` shows how a familiar workflow is translated into the ST look.

Plugin-specific notes:

- North star: the one-window workflow of modern all-in-one vocal suites (utility bar with input, key and limiter around
  three section icons; a full-width display above a scrolling row of module cards with live miniatures; harmonies as
  strings on a stage; effects as columns), in the family's silk style: smoked glass on near-black graphite, hairlines that
  fade at the ends, native menus.
- **Two hues** (`Source/ui/Style.*`): warm white (`style::controlColour()`) is what you set and the voice you hear, purple
  (`style::liveColour()`) is what the plug-in does to it (correction, reduction, harmonies, effects). Pairs of harmonies are
  shades of the two (`style::pairColour`). `Theme::danger` is for clipping only; no other colours.
- Few control types: one value field (`FillSlider`: fill, a bright line below it, fine threads that never cross the number), one
  quiet value (`InlineValue`), one knob (`makeKnob`: dark face, open outline, an arc from its start or centre), pills, slide
  switches, choices with the three shortening lines (`style::paintUnderline`), one label style in sentence case
  (`style::paintLabel`), one card grid (`ModuleDetail`, also used by the harmonies). Rarely needed controls sit behind More,
  locks and copy buttons appear on hover. Everything is drawn by us. No third-party names, presets, icons or artwork.
- A frame of the whole window stays under 10 ms at 2x (the "editor" test measures it; `--paint-profile` shows where the time
  goes, component by component). Soft shadows and gradients are what costs: `style::paintCard` draws a card's glass once per
  size into the image cache, do the same for other static gradients. On Windows, pictures live on the graphics card: test
  pictures are ARGB (an RGB one is converted pixel by pixel when read back, ~20 ms for the whole window).
- Parameters: `Source/Params.*` (IDs are permanent, never rename them). `lockParameters()` lists what each lock keeps out
  of presets (the locks are a uiState property; `defaultLocks` are closed at first); `getSessionParameters()` (de-esser
  Listen, Bypass) never comes from presets or A/B. The Shape analysis is part of the state.
- Module order: one parameter, `corr_order` (`ModuleOrder`, 720 orders of the six modules behind Tune, not automatable). The
  engine fades over about 30 ms into a new one. Everything works in mono and stereo: a stereo voice is analysed on its
  middle and both sides are resynthesised from the same marks.
- Instances: `getAllInstances()`, `copyToAllInstances (Lock)`. Favourite presets are user settings (`Favorites` in
  `Source/ui/Presets.*`), shared by every instance; tests must set `Favorites::testStore`.
- Routing: `Engine::Routing` (Mixing / Tracking, Mono / Stereo, Tune on in Tracking) is the only thing that changes the
  latency. It is re-timed on the message thread (`StVoxProcessor::applyPendingChanges`, inside `suspendProcessing`);
  everything else is allocation-free. `processBlock` works in chunks of at most 64 samples.
- DSP (`Source/dsp/`): `Engine.h` has the signal flow. `Pitch` is the heart: `PitchTracker` reads the pitch from a
  *darkened* copy of the voice (a vowel can ring its second harmonic above the fundamental: without the tilt "ah" around
  F4 reads an octave high) but places the pitch marks on the plain low-passed copy (on the dark one G2 no longer
  nulls). `PsolaVoice` resynthesises from grains at the marks and matches their loudness to the source
  (`loudness()`): an "ee" shifted up an octave would otherwise lose 19 dB. `Tune` hands its marks on to
  `Harmonizer` and the `Doubler` (two more PSOLA takes of the lead), so nobody needs a second analysis. Effects run delay,
  modulation, doubler, reverb, so that the first three can send into the reverb. `Scales.*` has scales, intervals and the voicings.
- AU: one bundle registers two components, `aufx` "ST Vox" and `aumf` "ST Vox (MIDI)" (see the end of `CMakeLists.txt`),
  because Audio Units only get MIDI as music effects and those can't be inserted on an audio track in Logic.
- Factory presets (`Source/FactoryPresets.cpp`) must not count on a key (it is locked by default): outside the category
  "Harmonies in Key" use intervals that also fit in Chromatic. `testPresets` holds each within 3 dB of the dry voice.
- UI (`Source/ui/`, design size 1100 x 700): `Utility` (bar at the top, section icons, status bar, scale popover),
  `Correction` (card row and the open card's controls), `Displays` (pitch, dynamics, spectrum), `Miniature` (the cards'
  live pictures), `Harmonies`, `Effects`, `Controls` (the few control types), `Presets` (browser over the header's preset name), `Strip` (multi-view).
  `PeakTap::read()` empties the tap, so each has exactly one reader.
- Verify: `StVoxPluginTests [names]` (transparency, tune, tracking, octaves, harmonies, gate, shape, deesser, eq, compressor,
  order, stereo, saturation, effects, doubler, limiter, stress, session, presets, browser, ui, editor, cpu), `--snapshot <dir> [filters]` (look at the PNGs; `--snapshot docs docs_`
  renews the pictures in `docs/`, then scale them to 1600 px), `auval -v aufx Stvx StAu`, `auval -v aumf Stvx StAu`.
  `--render in.wav out.wav [id=value ...]` renders a file latency-compensated, `--voice out.wav` writes the synthetic singer.
- The tests sing with a synthetic voice (`tests/Voice.h`). Check changes to Tune and the harmonies on real vocals too.
- Release: `scripts/release.sh`.
- Anything reusable belongs in st-shell, not here.
