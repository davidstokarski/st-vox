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
- Every drag and the wheel go through the shell's `Gestures.h`: `DragControl` has a `st::ValueDrag`, handles in the displays and on the stage
  stay under the pointer with a `st::PointerTrail` (Shift = fine). No speeds of our own. The handles answer like a control, too:
  `typeValue()` and `setValue()` in `Common.h`, `st::showParameterMenu`, and a `st::WheelTurn` that stays with the handle it turns.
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
- DSP (`Source/dsp/`): `Engine.h` has the signal flow. `Pitch` is the heart. `PitchTracker` keeps the best few periods of every
  frame (and "no voice") as candidates and takes the cheapest path through them, so what comes later can still correct what
  came before; the costs are at the top of `analyse()`. It reads the pitch from a *darkened* copy of the voice (a vowel can ring
  its second harmonic above the fundamental: without the tilt "ah" around F4 reads an octave high) but places the pitch marks
  on the plain low-passed copy (on the dark one G2 no longer nulls). A note keeps the place in the waveform its first mark got:
  that is chosen over several periods, and again while the voice is still rising out of near silence. `PsolaVoice` resynthesises
  from grains at the marks and matches their loudness to the source (`loudness()`): an "ee" shifted up an octave would otherwise
  lose 19 dB. What counts as voice depends on the level: the further below the voice so far, the clearer it has to be, or breath and
  room get tuned and sung along by the harmonies. `Tune`: `NoteChooser` decides on the note by the cheapest path as well (a price per
  change, more in a vibrato) and keeps the note it gave out until another is better by a margin, or a pitch between two notes flutters. It
  hands its marks on to `Harmonizer` and the `Doubler` (two more PSOLA takes of the lead), so nobody needs a second analysis.
  Harmonies have a line of their own: the interval changes with the lead's pitch on its way to the next note, a MIDI voice stays
  on its key and takes over only vibrato and drift. Effects run delay, modulation, doubler, reverb, so that the first three can
  send into the reverb. `Scales.*` has scales, intervals and the voicings.
- Key detection (`KeyFinder`, owned by `Tune`): hears the notes before Tune moves them and keeps the pitch each came to rest on, never
  rounded to a semitone: untrained singers land in between. Every scale is tried with its root at every twentieth of a semitone, "no
  scale" is one of the possibilities, and how flat or sharp the singer is comes out along with the key. `certainty` is
  about the notes of the scale: relative keys share them and count together. Fewer than four notes, or a melody that fits no scale,
  is "No clear key" and changes nothing; pentatonics are never chosen. The processor's timer sets root and scale as one undo step
  (`storeDetectedKey`), also with the window closed. `finish()` answers on the message thread, because a stopped host sends no audio.
  No parameter and nothing in the state. UI: `KeyEar`, `KeyProgress` and the row below the keys in `ScalePopover`.
- AU: one bundle registers two components, `aufx` "ST Vox" and `aumf` "ST Vox (MIDI)" (see the end of `CMakeLists.txt`),
  because Audio Units only get MIDI as music effects and those can't be inserted on an audio track in Logic.
- Factory presets (`Source/FactoryPresets.cpp`) must not count on a key (it is locked by default): outside the category
  "Harmonies in Key" use intervals that also fit in Chromatic. `testPresets` holds each within 3 dB of the dry voice.
- UI (`Source/ui/`, design size 1100 x 700): `Utility` (bar at the top, section icons, status bar, scale popover),
  `Correction` (card row and the open card's controls), `Displays` (pitch, dynamics, spectrum), `Miniature` (the cards'
  live pictures), `Harmonies`, `Effects`, `Controls` (the few control types), `Presets` (browser over the header's preset name), `Strip` (multi-view).
  `PeakTap::read()` empties the tap, so each has exactly one reader.
- Verify: `StVoxPluginTests [names]` (transparency, tune, tracking, octaves, harmonies, singer, key, gate, shape, deesser, eq, compressor,
  order, stereo, saturation, effects, doubler, limiter, stress, session, presets, browser, ui, feel, gone, editor, cpu), `--snapshot <dir> [filters]` (look at the PNGs; `--snapshot docs docs_`
  renews the pictures in `docs/`, then scale them to 1600 px), `auval -v aufx Stvx StAu`, `auval -v aumf Stvx StAu`.
  `--render in.wav out.wav [id=value ...]` renders a file latency-compensated, `--voice out.wav` writes the synthetic singer.
- `--bench [scenarios] [--all]` puts numbers on Tune (pitch, pulses missed, colour of a transposition, time on another note than the
  one meant) with a singer who is hard to follow (`tests/Singer.h`); `singer` in the normal tests holds the limits. Compare it before
  and after every change to `Pitch` or `Tune`. `--marks in.wav out.csv` writes the pitch marks of a recording, `--clips list.txt outdir`
  follows many recordings at once (pitch, hard tuning, a third above, the key found).
- Sessions of 0.1.0 (`state-compat`): what doesn't follow the pitch must sound identical. Tune, harmonies and doubler have a new engine
  since then: there latency, parameters and loudness are compared (`followsPitch()`).
- The tests sing with a synthetic voice (`tests/Voice.h`). Check changes to Tune, the harmonies and the key on real vocals too, and
  on untrained singers: Zenodo has vocadito (5578807, with pitch and notes marked by musicians) and Tararira (24750005, Beatles songs
  with their melodies), both CC BY 4.0. Keep them outside the repository.
- With `ST_COPY_AFTER_BUILD=ON` (see `build/CMakeCache.txt`) building the plug-in targets, or everything, replaces the plug-ins
  installed in `~/Library/Audio/Plug-Ins`. While developing, build only `--target StVoxPluginTests`.
- Release: `scripts/release.sh`.
- Anything reusable belongs in st-shell, not here.
