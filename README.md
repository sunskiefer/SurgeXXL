# SurgeXXL v0.3.1

![SurgeXXL's pages](docs/img/pages.png)

**[User guide](docs/USER_GUIDE.md)** · **[Download](https://github.com/sunskiefer/SurgeXXL/releases/latest)** · **[What's new](CHANGELOG.md)**

**Surge XT, the Surge Synth Team's open-source hybrid synthesizer, as a native instrument for the Akai Force and MPC, Gen 1 and Gen 2 (MPC OS
3.x, VST2 through [mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins)).**

SurgeXXL is Surge XT 1.3.4's own sound engine, built headless (the way Surge's VCV Rack modules build it) for
32-bit (Gen 1) and 64-bit (Gen 2) ARM, with its own black metal panel, amber LCD screens and knobs lit by a line of amber light. It plays every Surge factory and third-party patch
(3008) and wavetable (761), plays MPE, loads your own patches and wavetables, saves your sounds, and keeps everything with the
MPC project.

> [!NOTE]
> **0.3.1 is tested on an Akai Force (Gen 1, MPC OS 3.9.1). The Gen 2 build passes the same offline tests but has not been run on a
> real Gen 2 machine yet.** Gen 1 takes the `armv7` zip, Gen 2 (MPC Live III, XL, One G2, Key 37 G2) the `aarch64` one. Install it **on its own**, not in a batch: the package is about 450 MB
> unpacked (see the [release notes](https://github.com/sunskiefer/SurgeXXL/releases/latest)). Every build is also tested
> as the Force binary under an ARM emulator (see [Testing](#testing)). Report anything odd under Issues.

## What's in it

- **Surge XT's engine, unchanged**: 2 scenes, 3 oscillators each (Classic, Sine, Wavetable, S&H Noise, FM3,
  FM2, Window, Modern, String, Twist, Alias), 2 filters per voice in 8 configurations with all of Surge's filter types,
  the waveshaper, Amp and Filter EG, 6 voice and 6 scene LFOs (Step Seq, MSEG, Formula and the rest), the modulation
  matrix, 16 FX slots (every Surge effect but Spring Reverb), the 8 macros; MIDI notes and velocity, pitch bend, channel and poly pressure, mod wheel and the other CCs, sustain.
- **All the patches and wavetables**: Surge's factory and third-party collections, folder by folder.
- **MPE**: every note bends, slides and is pressed on its own, up to 15 at once. 82 MPE patches have their own list. See [MPE](#mpe).
- **Your own**: SAVE writes the sound as `<patch> - SurgeXXL 001`, `002`... into `/sdcard/SurgeXXL/Patches/SurgeXXL`;
  wavetables (`.wt` or `.wav`) you copy into `/sdcard/SurgeXXL/Wavetables` appear in the list (RESCAN while the
  plugin is open). Your files come first in both lists.
- **Pictures of the wavetables**: the OSC page draws the selected table (all 761 shipped tables have one).
- **Every page on Q-Links** (they follow the page on screen), 8 knobs per Q-Link page, in an order you can change with the SurgeXXL Q-Link Map.
- **Left out**: the Audio In oscillator is in the list but silent, because MPC sends no audio into an instrument. Spring Reverb (Surge's own build flags it as not working on 32-bit Linux). The 16 patches that use it
  load with that slot off. Airwindows (Surge's effect with 56 Airwindows algorithms inside) is in: 538 patches use it.
  MTS-ESP microtuning is off (it needs a host-wide library); Scala tunings in patches work.

## MPE

![The MPE patches](docs/img/patches.png)

- **From a tablet:** [Force Virtual Controller for Android](https://github.com/sunskiefer/mpc-virtual-controller-app) 1.0.9 or later. Slide up
  or down on a pad for pitch, left or right for the sound you choose (cutoff, resonance, drive, detune, wave, FM, vibrato, volume and
  more). Only that note moves. The app reaches SurgeXXL through its own login; nothing new listens on the network.
- **From an MPE controller:** put it on a MIDI track with **MPE In** as the output. Checked in the offline tests only, not yet with a
  real controller.
- **Recording:** the tablet's pads appear in MPC as the MIDI input **MPE Pads**; **MPE In** plays the recorded track back.

Step by step: [the MPE chapter of the user guide](docs/USER_GUIDE.md#4-mpe).

## The pages

MPC shows eight tabs; press a tab again for its next page (PATCHES, MACROS, VOICE are all on PATCH). Most pages show **the
edited scene** (the SCENE keys) and **the selected** oscillator, LFO or FX slot. Every knob is also on a Q-Link; an LCD without
a knob takes a tap and then the data wheel.

| Page | Controls |
|---|---|
| OSC | OSC 1/2/3; the patch, `<` `>` and LOAD; TYPE (12), KEYTRACK, RETRIG; the wavetable's name, folder and picture, `<` `>` (a table), `<<` `>>` (a folder), RESCAN, tap the screen and turn the wheel to go through the list; PITCH, OCT; the type's seven parameters |
| MIXER, SCENE | Osc 1-3, Ring 12, Ring 23, Noise: level, MUTE, SOLO, filter 1 / both / filter 2; pre-filter gain; the scene's volume. FM routing and depth, noise colour, drift, pan, width |
| FILTER | Route (8), waveshaper and drive; filters 1 and 2: type, subtype, cutoff, resonance, EG amount, keytrack; feedback, balance, highpass; LINK (resonance), OFFS (filter 2 as an offset) |
| ENV, LFO | Amp and filter EG with Digital / Analog and the three shapes; LFO 1-3 and S-LFO 1-3: shape, trigger, unipolar, rate, phase, amount, deform and its own envelope |
| STEP SEQ | The selected LFO's 16 steps, loop start and end |
| MOD | TARGET, LEARN, CLEAR, DEPTH, ROUTING (past the last one: NEW), SOURCE |
| FX, FX SLOTS | The slot, its effect, ON, its twelve parameters, the chain's bypass; all 16 slots as keys, four sends, four returns |
| PATCHES | FACTORY, 3RD PARTY, MPE, USER, FAV; 14 big rows; FOLDER (pick a folder), PAGE UP / DN, FLD `<` `>`, A - Z (the next first letter), LOAD, SAVE, FAV, INIT PATCH |
| MACROS, VOICE | The 8 macros with the patch's names; play mode, scene mode, volume, polyphony, portamento, bend up / down, split point, PANIC |

**Patches load by themselves.** Tap a row, press `<` `>` or turn the data wheel: a third of a second after you stop, the sound fades
out, the patch loads and fades in. Nothing is skipped, and keys pressed while it loads play when it is there. LOAD loads at once.

The other six voice LFOs and scene LFOs (Surge's 4-6) still run as the patches use them; the pages show 1-3 of each
because the Force's own automation covers the rest. MSEG and Formula LFOs play as the patch made them (they are
not edited here).

## Folders

The plugin finds its data next to its library (`<plugin folder>/data`: Surge's patches, wavetables, presets,
tunings) and keeps your files in a `SurgeXXL` folder beside the `Synths` folder it is installed in:
`/sdcard/SurgeXXL` for `/sdcard/Synths`, `/media/<card>/SurgeXXL` on a card. It makes `Patches/` and
`Wavetables/` there the first time it runs. Reinstalling or updating the plugin never touches it.

## Crash log

`/sdcard/SurgeXXL/surgexxl.log` (next to your Patches and Wavetables) records each instance, each LOAD and project
restore, and, if the plugin brings MPC down, where it happened. Attach it to an Issue.

## The project, presets and state

The whole sound is saved with the MPC project: every parameter, the modulation, the wavetables, the step sequences
and MSEGs (Surge's own patch format), plus what the pages are showing. It is larger than most plugins' state
(50-210 KB of text); see docs/UPSTREAM.md.

## CPU

SurgeXXL runs at MPC's 44.1 kHz with Surge's own 2x oversampled oscillators, on the Force's Cortex-A17 with NEON (the
build targets it). The polyphony limit is 2-32 (Surge's default 16; half of Surge's 64). A patch with many unison
voices costs more per note.

## Q-Links

Each page's controls are on its Q-Link pages, 8 knobs each (the Force's eight knobs), in the order of `qlinks.json`.
Change the order with the **SurgeXXL Q-Link Map** (number the controls on a picture of each page, save
`surgexxl-qlinks.json`), then build with it as `qlinks.json`. Triggers (LOAD, SAVE, PANIC, LEARN...) are touch only.

## Building

```
git clone --recursive https://github.com/sunskiefer/SurgeXXL && cd SurgeXXL
pip install ziglang Pillow numpy cairosvg # plus cmake, ninja and a host gcc
./build.sh                                # -> build/package/ (Gen 1) and build/package-gen2/ (Gen 2)
```
No Docker. `SXXL_WT_PICTURES=0 ./build.sh` builds without the wavetable pictures (a lighter skin).
The panel, the keys and the knobs are rendered in Blender by `tools/plates.py` (`pip install bpy`) into `art/plates/`, which is in
the repo; only a change to the pages (`tools/panel.py`) needs it again. Releases: mpc-vst-plugins' `tools/release.py` (docs/RELEASING.md there), license `GPL-3.0-or-later`.

## Testing

`test/run_tests.sh [arm|arm64|x86|all] [--patches all|N]`:
- `test/engine_test.cpp`: every parameter answers; continuous and option round trips; every Nth patch (or all) loads
  and plays a chord with bounded output, counting the patches that had a removed FX; every FX type plays; the
  wavetables (picture numbers, a user wavetable added and rescanned); SAVE; the state restored on a second instance;
  LEARN; the browser (tabs, folders, wheel, auto-load, favourites) and MPE. As the Gen 1 build under `qemu-arm` and the Gen 2 build under `qemu-aarch64`.
- mpc-vst-plugins' `tools/host_test.c` on the whole plugin (wrapper and engine): names, set/get, option stepping by
  wheel and Q-Link, the long lists' stepping, popups, note to audio, MPC's STOP quirk, the chunk, CC Q-Links, two threads.
- `tools/check_qlinks.py`, in every build: each page has its Q-Links in both of MPC's Q-Link files, and each moves a control on that page.
- The skin: `./build.sh --skin-only`, then `tools/preview.py` (the pages above are its output).

## Credits and licences

- **SurgeXXL** (the plugin layer, the pages, the tools): L'Cronx, GPL-3.0-or-later.
- **Surge XT**: the Surge Synth Team and contributors, originally by Claes Johanson (Vember Audio), GPL-3.0-or-later
  (`third_party/surge`, see `src/VENDORED.md`), with its libraries under their own licences: the sst libraries
  (GPL-3.0, MIT), LuaJIT (MIT), SIMDe (MIT), fmt (MIT), PEGTL (MIT), Mutable Instruments' eurorack code (MIT),
  libsamplerate (BSD-2), pffft (BSD-like), tuning-library (MIT), sqlite (public domain) and JUCE 7's core, audio
  basics, audio formats and DSP modules (GPL-3.0). The factory and third-party patches and wavetables are Surge's,
  by their authors, distributed with Surge under its licence.
- **Artwork**: the panel, keys and knobs since 0.3.0 are L'Cronx's own (rendered in Blender by `tools/plates.py`), GPL-3.0-or-later.
  The letters are Roboto (The Roboto Project Authors, SIL OFL 1.1, `art/fonts/OFL.txt`).
  The art of 0.1.0-0.2.0 is still in the repo (`art/valley`, `art/vcv`, `art/bazzline`) but no longer in the plugin: Valley Audio's
  sliders and Rogan knobs (ValleyRackFree, GPL-3.0-or-later; the Rogan knobs are Valley's recolouring of VCV's Component
  Library, CC BY-NC 4.0), VCV's CKSS switch (CC BY-NC 4.0), LXRXXL BAZZLINE's fader box, cap and lit key, and Titillium Web
  (SIL OFL 1.1).
- **ALSA headers** (`third_party/alsa`): the ALSA project, LGPL-2.1-or-later; the plugin opens the device's own ALSA library.
- **mpc-vst-plugins** (the VST2 wrapper, the skin builder): sd88me and contributors.

SurgeXXL is not affiliated with or endorsed by the Surge Synth Team or Akai Professional.
