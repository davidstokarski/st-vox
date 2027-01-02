# ST Vox

A complete vocal chain in one window: pitch correction, gate, automatic EQ, de-esser, EQ, compressor and saturation,
eight harmony voices that follow the key or a MIDI keyboard, and delay, reverb, modulation and a doubler behind them.
Every module has a live picture on its card and a full-width display you can work in, so you always see what it does to
the voice. It is part of the ST family, built on [st-shell](https://github.com/davidstokarski/st-shell): the same
header, presets, A/B, undo, multi-view and design language as [ST Comp](https://github.com/davidstokarski/st-comp),
[ST EQ](https://github.com/davidstokarski/st-eq), [ST Sat](https://github.com/davidstokarski/st-sat) and
[ST Master](https://github.com/davidstokarski/st-master).

![ST Vox](docs/screenshot.png)

**Download (macOS 11 or later, Apple Silicon + Intel):**
[ST-Vox-macOS.zip](https://github.com/davidstokarski/st-vox/releases/latest/download/ST-Vox-macOS.zip).
Copy `ST Vox.vst3` to `~/Library/Audio/Plug-Ins/VST3/` and `ST Vox.component` to `~/Library/Audio/Plug-Ins/Components/`.
The same folders in `/Library`, for every user of the Mac, work too.
The builds are ad-hoc signed. If macOS blocks them, run
`sudo find /Library/Audio/Plug-Ins ~/Library/Audio/Plug-Ins -name "ST Vox.*" -exec xattr -dr com.apple.quarantine {} +`.
It asks for your Mac password, which stays invisible while you type.

**Download (Windows, 64-bit):**
[ST-Vox-Windows.zip](https://github.com/davidstokarski/st-vox/releases/latest/download/ST-Vox-Windows.zip).
On Windows (64-bit, VST3), extract the zip and run `Install.cmd`, or copy `ST Vox.vst3` to
`C:\Program Files\Common Files\VST3\`. The builds aren't code-signed yet: if Windows warns you, choose More info, then Run anyway.

**Download (Linux, 64-bit):**
[ST-Vox-Linux.tar.gz](https://github.com/davidstokarski/st-vox/releases/latest/download/ST-Vox-Linux.tar.gz).
On Linux (64-bit Intel / AMD, VST3; Ubuntu 22.04, Debian 12, Fedora 36 or newer), extract the archive and run `./install.sh`,
or copy `ST Vox.vst3` to `~/.vst3/`.

## Quick start

1. Put ST Vox on the vocal track. Leave **Voice** on Mono for a single voice; Stereo is for doubles, groups and finished stems.
2. Set the song's **Key** at the top right. Tune corrects to it and the harmonies follow it. If you don't know the key, click the
   small waveform beside **Key** and sing: ST Vox sets key and scale once they are clear, after 8 to 25 seconds of singing.
3. Click the preset name and try a few: the list stays open while you listen, and the star keeps favorites for every
   project. Or switch modules on one by one; a click on a card opens its controls and its display.
4. Open **Shape**, click **Analyze** and play about ten seconds of the vocal. Then choose a target.
5. Go to **Harmonies**, pick a voicing at the top, and drag the heads: left and right is pan, up and down is level.
6. Recording through it? Switch **Monitoring** to Tracking for low latency, and back to Mixing afterwards.

## Correction

The seven modules run in the order of their cards, and the order is yours: **drag a card** (or right-click it) to put, say,
the compressor in front of the EQ. Tune always comes first, because the harmonies sing what it hears. **More** on a card
opens the settings that are rarely needed.

- **Tune** moves notes to the scale. **Attack** is the speed, **Tolerance** leaves notes alone that are close enough,
  **Humanize** lets vibrato and drift live on long notes. **Pitch** transposes (semitones in Chromatic, scale steps
  otherwise), **Formant** changes the vocal colour without the pitch. With Attack at 0 only those two work.
  Click the keys beside the display, or the pencil next to Key, to take single notes out of the scale.
- **Gate** opens above one threshold and closes below a second, lower one. Drag both in the display. **Depth** decides whether
  it closes completely or only turns the pauses down.
- **Shape** learns the average spectrum of the voice and works out the EQ that brings it to one of nine targets.
  **Dynamics** evens out resonances and harsh syllables from moment to moment (Mixing only).
- **De-Esser** compares the sibilant band with the whole voice, so it works the same on quiet and loud lines. Drag the
  band in the display, or click **Listen**.
- **EQ**: eight bands. Drag a point (Option holds to one axis); the wheel over it sets Q, with Cmd the gain, and over a cut its slope.
  Double-click types the frequency, Tab goes on to gain and Q. Cmd-click resets the gain, Option-click switches the band on or off, and
  **Shift-Cmd-click inverts the gain**: boost to find the spot, then turn it into the same cut. (Cmd is Ctrl and Option is Alt on
  Windows and Linux.) **Gain Scale** turns the whole curve up or down.
- **Compressor**: **Opto** (smooth, with tube colour), **FET** (fast and forward), **Multi** (three bands pulled
  together from above and below). The level is made up automatically. **Mix** blends the dry voice back in for parallel
  compression; under More are **Attack**, **Release**, **Ignore Below** (so plosives can't pump it) and **Tube**.
- **Saturation**: Tape and Tube (analog models) or Digital, 4x oversampled and level-matched. Below **Low Cut** the voice stays clean.

## Harmonies

![Harmonies](docs/harmonies.png)

Four pairs of voices, sung by the corrected lead. A voicing sets the intervals of all four; every pair has its own
interval, octave, level, pan and formant. **Edit** switches between both voices together and one side at a time.

- **Vary Pitch** and **Vary Time** give each voice its own small pitch and timing drift, like separate takes.
- **Snap to scale** keeps the voices on scale notes while the lead slides between them.
- **MIDI** lets the voices sing the notes you play. **Hold** keeps the last chord, **Unison** puts several detuned voices
  on each note. In Logic use *ST Vox (MIDI)* from the *MIDI-controlled Effects* (an Audio Unit only receives MIDI there)
  and choose the vocal track as its side chain; in other hosts route a MIDI track to ST Vox.
- With **Mute lead** only the harmonies and their effects play.
- On the stage the wheel over a head sets its level. Double-click a voice to put it back to its place; double-click the lead to type its level.

## Effects

![Effects](docs/effects.png)

- **Delay**: Analog, Multitap, Tape, and Dual with separate times left and right. Times are note values or free.
- **Reverb**: Hall, Plate and Ambience.
- **Modulation**: Chorus, Flanger and Phaser.
- **Doubler**: two more takes of the lead, sung again by ST Vox instead of delayed copies. Each drifts in pitch and time on
  its own, so the sum doesn't sound like a chorus and holds up in mono. **Timbre** makes one take smaller, one bigger.
- Below the line is where the sound goes: how much of the **Lead** and the **Harmonies** an effect gets, and how much of it
  goes on **To Reverb**, so echoes and takes sit in the same room. **Duck** turns delay or reverb down while the lead sings.

## Good to know

- **Latency** at 48 kHz, reported to the host: Mixing 69.6 ms; Tracking 2.3 ms, about 10 ms more while Tune is
  on. Mono and stereo are the same. It never changes when you turn a knob, only with these switches.
- Everything works in stereo too. A stereo voice is tuned as one and keeps its image; the harmonies sing its middle.
- **Several instances**: move the mouse to the bar at the top, and the small copy symbol beside **Monitoring** and **Key**
  sets every other ST Vox in the session the same way. One click puts the whole song into Tracking and back.
- **Locks**: presets leave everything with a closed lock alone. Input, voice, monitoring and key are locked at first.
  The padlocks appear while the mouse is over the bar.
- Controls, and the lines and handles in the displays: drag or use the wheel, Shift for fine steps with both, double-click to type a
  value, Command-click (Ctrl-click on Windows and Linux) or Option-click to reset, right-click for more. A threshold line can be taken
  anywhere along it. While a control turns the pointer is hidden; afterwards it is back where the drag began.
- CPU at 48 kHz on an Apple Silicon Mac: 0.2 % of a core for Init, about 4.5 % with everything on.

## Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSTVOX_BUILD_TESTS=ON && cmake --build build
./build/tests/StVoxPluginTests_artefacts/Release/StVoxPluginTests                 # tests (add names to run only some)
./build/tests/StVoxPluginTests_artefacts/Release/StVoxPluginTests --snapshot out   # editor snapshots
auval -v aufx Stvx StAu && auval -v aumf Stvx StAu
```

Uses `../st-shell` when present (else fetches it) and JUCE from `../.st-deps`. Release: `scripts/release.sh`.

## License

Copyright © 2026 David Stokarski. ST Vox is free software under the
[GNU Affero General Public License, version 3](LICENSE) (`AGPL-3.0-only`), and so is every version published before the
license was added. Use it, change it and share it: whoever gets a copy from you, changed or not, gets the same
license and the source code. There is no warranty.

The license does not cover the names "ST Vox" and "Stokarski Studios" or the ST logo (its section 7e). Pass on unchanged
copies under them, but give a changed version a name and a logo of its own.

Built on [ST Shell](https://github.com/davidstokarski/st-shell) and [JUCE](https://juce.com) (both AGPL-3.0). All licenses of
parts by others:
[THIRD-PARTY-LICENSES.txt](https://github.com/davidstokarski/st-shell/blob/main/resources/licenses/THIRD-PARTY-LICENSES.txt).
