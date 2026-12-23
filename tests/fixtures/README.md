# State fixtures

Saved by the **released** ST Vox 0.1.0 binaries (arm64, installed 18 December 2026, 229 parameters, the code of commit `f6b2d67`),
hosted as VST3 and as both Audio Units (effect and MIDI-controlled effect). Never regenerate them with new code: they stand for the
sessions people already have. `../StateCompat.cpp` loads them (`StVoxPluginTests --state-compat`, also part of the normal run).
The redesign has since been installed over them; the untouched bundles are kept in `dist/installed-before-redesign-2026-12-19` of the
main checkout (not in git; SHA-256 of the AU's binary `6cfdf001...`, of the VST3's `7efbb1b9...`).

An earlier build of 16 December also calls itself 0.1.0 (the universal one first put into `dist/ST Vox 0.1.0`). It has 217 parameters: 7 that
were dropped before the release (`tune_retune`, `shape_output`, `opto_gain`, `fet_time`, `multi_time`, `dly_duck_on`, `rev_duck_on`)
and lacks others that came later. The `early_*` sessions are from it; what counts for them is what the released 0.1.0 makes of them
(`early_*.au` and the table).

| File | What |
|---|---|
| `sessions-0.1.0.tar.gz` | per state `<state>.vst3` (the component chunk a VST3 host stores) and `<state>.au` (the `jucePluginState` data of the AU's ClassInfo after it loaded that chunk; both AUs give the same); `user.stpreset`: a preset saved with the header's Save button |
| `released-params.csv.gz` | every parameter: host ID, param ID, name, default, steps, unit, texts, choices, and its value after the old plug-in loaded each state |
| `released-typed.csv.gz` | what typing a text gives: the plug-in's own texts and `typedTexts()` (`../StateCompatShared.h`) |
| `released-host.csv.gz` | which binaries these were (size, hash), latency per state, the AU's parameter list, the reference renders (latency, hash of the input, a hash per 4096 or more samples, 64 levels in dB) |
| `released-renders.f32.gz` | 5 x 48 samples of each render and channel as floats, in the order of `renderSpecs()` |

States (106):

- `default`; `dense` (nothing at its default); `random0..7`; `sweep000..100` (every parameter at that percentage of its range)
- `chain*`, `tracking_*`, `comp_*`, `ordered` (another order of modules), `key_custom`, `bypass`: the Correction chain in every routing
- `harmonies*`, `voicing` (picked in the editor), `midi*`, `effects*`: the other two sections
- `shape_heard` (Analyze pressed, then sung to: the `shapeProfile`), `shape_tracking`
- `ui_*`: what the editor writes: opened (`ui_default`, `ui_chain_opened`), Gate card, its More, Harmonies, third pair, Effects and
  Correction clicked one after another (`ui_gate` ... `ui_back`), three window sizes with other locks, modules and EQ range (`ui_large`,
  `ui_small`, `ui_largest`)
- `edited` (knobs, switches and fields moved with the mouse), `undo` (then steps back and forward)
- `preset00..38` (every factory preset, stepped through with the header's arrow), `preset_no_locks`, `preset_locks`, `preset_all_locks`
  (a preset loaded over `dense`), `user_saved`, `user_reloaded`, `user_unlocked`, `ab_a`, `ab_b`

Menus are native, which the capture can't click: the locks and the EQ range were put into the session the way the editor writes them,
then the old plug-in loaded and saved it itself.

The test signal (3.2 s, `makeSignal()`) is the synthetic voice of `../Voice.h`, rounded so that every compiler makes the same floats;
its hash is checked first.

## Exact or with a tolerance

Two instances, VST3 and both AUs all give the same bits. The harmonies' and effects' random movement goes on from block to block
and isn't reset, so the capture and the test do the same steps before they play (`makeReady()`).

- Sessions with Tune, harmonies or the doubler on (`followsPitch()` in `StateCompat.cpp`): the pitch engine was rewritten after 0.1.1, so
  their samples differ on purpose. Latency and values are compared as everywhere, of the sound only the loudness: the whole within 1 dB,
  90 % of the 50 ms levels within 2.5 dB (4.5 dB with MIDI, whose voices can be far from the lead). Everything below is about the rest.
- Optimised arm64 Mac builds (the references' own arithmetic): loaded values and every sample must be identical.
  Values that went through a second save or preset may be off by 2e-7, because the released version's are too. There the test
  compares the numbers both write to the session file, exactly.
- Sessions with Tape, Tube or the compressor's tube colour: those were rebuilt on analog models after 0.1.1, so the renders are a
  reference for level only (1.25 dB in every stretch above -50 dB), and an open window must not change the sound. The random settings
  in the released AU leave them off.
- Other builds (Intel, Windows, Debug): values 1e-6, kept samples -30 dB in each piece, levels 0.25 dB. The same code built for
  arm64 without fused multiply-add is at most -38.9 dB and 0.05 dB off (one preset; nearly all are below -70 dB), and no further with
  1e-6 of noise added to the voice. Try it with `-DCMAKE_CXX_FLAGS="-ffp-contract=off -DSTVOX_OTHER_ARITHMETIC"`.

If a new compiler breaks "identical" in *every* render, `default` included, by very little, build commit `f6b2d67` (0.1.0) with that
compiler: if it differs in the same way, the sound engine hasn't changed.

The side-by-side part (the same sessions and random settings in the released AUs and in this build, new sessions opened by the old
version) needs the released `ST Vox.component`: in `$STVOX_RELEASED_AU`, in any folder of `dist/` in the checkout or above it (that is
where the kept copy is), or installed. It is recognised by its binary (not the earlier build's) and the part is skipped when there is none.

## What the test needs from the window

It opens the window on every session and draws it, whatever it looks like. Beyond that it uses `driveFramesManually()`, `stepFrame()`,
`getCorrection()`, the class `SpectrumDisplay` with `setRange()`, the size 1100 x 700, and clicks at these places (points of that size):
Gate card (492, 492), its More (448, 492), Shape card (650, 492) and its Analyze (547, 562), Correction / Harmonies / Effects (446 / 550 / 654, 92),
third pair of voices (100, 590).

## A new release

Build `capture/`, run it on the released bundles (they are loaded where they are, nothing gets installed or registered), add its
output here under names of that version and teach `StateCompat.cpp` to go through both.

    cmake -S tests/fixtures/capture -B <dir> -G Ninja -DCMAKE_BUILD_TYPE=Release -DJUCE_DIR=<JUCE>
    CFFIXED_USER_HOME=<empty folder> <dir>/capture_artefacts/Release/capture "<ST Vox.vst3>" "<ST Vox.component>" <version> <outdir>

With `early` at the end it only writes the `early_*` sessions (run that first, on the earlier build, into the same folder).
Its clicks and drags fit the 0.1.0 editor: for a later one, check the coordinates with the `<version>-editor-*.png` it writes.
