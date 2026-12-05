
![SurgeXXL's OSC page on a Force](docs/img/osc-force.png)
![The waveform view updates](docs/img/waveform.gif)

# SurgeXXL

**Surge XT, the Surge Synth Team's open-source hybrid synthesizer, as a native instrument for the Akai Force (MPC OS
3.x, VST2 through [mpc-vst-plugins](https://github.com/sd88me/mpc-vst-plugins)).**

SurgeXXL is Surge XT 1.3.4's own sound engine, built headless (the way Surge's VCV Rack modules build it) for the
Force's 32-bit ARM, with eight pages drawn in the look of [InterzoneXXL](https://github.com/sunskiefer/InterzoneXXL)
(Valley's sliders and Rogan knobs, VCV's switches) and the mixer faders and lit keys of
[LXRXXL BAZZLINE](https://github.com/sunskiefer/LXRXXL-BAZZLINE). It plays every Surge factory and third-party patch
(3008) and wavetable (761), loads your own patches and wavetables, saves your sounds, and keeps everything with the
MPC project.

> [!NOTE]
> **Status: 0.2.0, the first version that can start on a Force.** 0.1.0-0.1.3 could not make an instance (MPC runs it
> with no `HOME`; the crash log said so), so the plugin loaded nothing. Install it **on its own**, not in a batch: the
> package is about 450 MB unpacked (see the release notes). Every build is tested offline: the engine and mpc-vst-plugins' host
> test on x86, and the Force binary itself under an ARM emulator, both with no HOME as MPC runs them (see [Testing](#testing)). The first device test
> decides the voice count a Force can carry (see [CPU](#cpu)). Report anything odd under Issues.

## What's in it

- **Surge XT's engine, unchanged**: 2 scenes, 3 oscillators each (Classic, Sine, Wavetable, S&H Noise, Audio In, FM3,
  FM2, Window, Modern, String, Twist, Alias), 2 filters per voice in 8 configurations with all of Surge's filter types,
  the waveshaper, Amp and Filter EG, 6 voice and 6 scene LFOs (Step Seq, MSEG, Formula and the rest), the modulation
  matrix, 16 FX slots (every Surge effect but Spring Reverb), the 8 macros; MIDI notes and velocity, pitch bend, channel and poly pressure, mod wheel and the other CCs, sustain.
- **All the patches and wavetables**: Surge's factory and third-party collections, browsed by category.
- **Your own**: SAVE writes the sound as `SurgeXXL 001`, `002`... into `/sdcard/SurgeXXL/Patches/SurgeXXL`;
  wavetables (`.wt` or `.wav`) you copy into `/sdcard/SurgeXXL/Wavetables` appear in the list (RESCAN while the
  plugin is open). Your files come first in both lists.
- **A live waveform**: the OSC page draws one cycle of the selected oscillator (any type, as its parameters and table
  are set, the morph position too) and redraws it, left to right, when you change them. Its pace is in
  `/sdcard/SurgeXXL/display.conf` (see [The waveform display](#the-waveform-display)).
- **Audio input** through the **SurgeXXL Audio Send**, a small insert effect in the package: put it on a track and
  SurgeXXL hears that track (see [Audio input](#audio-input)).
- **Double tap to reset**: a double tap on a knob or slider sets it back to Surge's default for it; Enter still opens
  MPC's value overlay.
- **Every page on Q-Links**, 16 per Q-Link page (two knob banks, switched with the Force's KNOBS button), in an order you can change with the SurgeXXL Q-Link Map.
- **Left out**: Spring Reverb (Surge's own build flags it as not working on 32-bit Linux). The 16 patches that use it
  load with that slot off. Airwindows (Surge's effect with 56 Airwindows algorithms inside) is in: 538 patches use it.
  MTS-ESP microtuning is off (it needs a host-wide library); Scala tunings in patches work.

## The pages

![SurgeXXL, its eight pages](docs/img/pages.png)

*The eight pages with the factory patch Harmonic Sweep loaded and a dozen routings added (the blue dots, the MOD
list), rendered from the plugin by `tools/screenshots.py` (see [Screenshots](#screenshots)).*

MPC shows eight tabs. Most pages show **the edited scene** (A or B: the SCENE buttons on PATCH, Surge's own
"Active Scene") and, where there are several, **the selected** oscillator, LFO or FX slot: pick one and every control
shows that one.

| Page | Controls |
|---|---|
| OSC | OSC 1/2/3, TYPE (12), the type's seven parameters (sliders, named for the type), Keytrack, Retrigger, Pitch, Octave; the waveform (live); the wavetable: its name and folder, `<` `>` (one table), `FOLDER` (the folder before / after), RESCAN, TABLE (a Q-Link through the list) |
| MIXER | Osc 1-3, Ring 1x2, Ring 2x3, Noise: level (fader, value in the window), MUTE, SOLO, ROUTE (F1 / BOTH / F2); Pre-Filter gain; FM routing and depth, Noise Color, Osc Drift; the scene's Volume, Pan, Width |
| FILTER | Filter configuration (8), waveshaper type and drive; Filter 1 and 2: type, subtype, cutoff, resonance, FEG amount, keytrack; Feedback, Balance, Highpass; Link Resonance, Filter 2 Offset Mode |
| ENV / LFO | Amp EG and Filter EG: A, D, S, R, Digital / Analog, the three shapes; LFO 1-3 and S-LFO 1-3 (Surge's voice LFOs 1-3 and scene LFOs 1-3): shape, rate, phase, amplitude, deform, trigger, unipolar, and its envelope (delay, attack, hold, decay, sustain, release) |
| STEP SEQ | The selected LFO's 16 steps (bipolar), loop start and end. The LFO plays them when its shape is Step Seq |
| MOD | The scene's modulation routings as a list, seven rows at a time: number, SOURCE (change it in place), TARGET (a tap selects the row), DEPTH (a slider, value beside it); NEW, CLEAR, CLEAR ALL, UP / DOWN (see [The MOD page](#the-mod-page)) |
| FX | The 16 slots (A and B inserts, sends, globals 1-4); the selected slot's type, its twelve parameters (named for the type), On; the scene's four send levels and the four returns; FX Chain bypass |
| PATCH | The patch browser (`<` `>`, `CAT`, PATCH on a Q-Link; the pop-over's BROWSE is the bigger one), LOAD, SAVE, the loaded patch's name; the 8 macros with the patch's own names; Scene A/B, Scene Mode, Play Mode, Poly Limit, Portamento, Bend Up / Down, Split Point, Volume, PANIC |

The other six voice LFOs and scene LFOs (Surge's 4-6) still run as the patches use them; the pages show 1-3 of each
because the Force's own automation covers the rest. MSEG and Formula LFOs play as the patch made them (they are
not edited here).

## The VOICE / PATCH pop-over

![The pop-over over the OSC page: BROWSE grouped by source, the keyboard with a search, VOICE](docs/img/popover.png)

![Browsing with the pop-over, step by step: a type, a patch, the data wheel, SOURCE All, a search, REVERT, VOICE](docs/img/popover.gif)

*Rendered by `tools/screenshots.py` (`popover`, `browse`) from the plugin, with the factory patch Harmonic Sweep
loaded, not filmed: the white circle is where the finger taps, the ring bottom right the data wheel turning.*

The orange triangle in the top left corner of every page opens the VOICE / PATCH pop-over over the whole page; the
triangle again, or **CLOSE**, closes it. It stays open when you go to another page. Its tabs show:
- **BROWSE**, the patch browser: **SOURCE** (All, Factory, User, each third-party author), **TYPE** (All, then the
  types that source has: Basses, Leads, Pads...) and the **PATCHES** of both, seven rows each. It opens on the loaded
  patch's source and type.
  - A tap on a row selects it; a patch loads a moment later. **REVERT** puts back the sound you had before the first
    patch you loaded since opening the pop-over.
  - **The data wheel** steps the selection in the column with the orange frame: the one you touched last. A tap on a
    column's title (SOURCE, TYPE, PATCHES) gives it the wheel without changing anything. A patch loads only where the
    wheel stops; a push of the wheel loads it at once (on SOURCE and TYPE a push moves the wheel to the next column).
    The macros on BROWSE don't take the wheel.
  - **Scrolling**: drag the rows with a finger, drag a column's scroll bar (its thumb shows how much of the list the
    rows are, and where), or UP / DOWN for a page.
  - **SEARCH** opens a keyboard: the patch list follows what you type (every word must be in the name, capitals or
    not), within the source and type selected. **DONE** goes back to the lists, **X** clears the search.
  - Each patch row shows its source and type where the lists don't (with SOURCE All and TYPE All: "A.Liv, Winds"), so
    four patches called "Clarinet" can be told apart. With SOURCE All and a TYPE, or with a search, the patches are
    grouped by source, each source in a box under its name and number of patches.
  - **OPTIONS**: *Group the patches by source*, *Source and type on each patch*. They are kept for every instance in
    `/sdcard/SurgeXXL/browser.conf`.
- **VOICE**: the edited scene (A / B), Scene Mode, Split Point, Play Mode, Poly Limit, Portamento, Bend Up / Down,
  Volume and PANIC.

Both have the patch's 8 macros along the bottom. The page's Q-Links stay the page's while the pop-over is open (MPC
fixes them per page); the PATCH page has the same controls on its Q-Links.

## Modulation from a page

![Routing LFO 1 from the OSC page, step by step](docs/img/mod-pick.gif)

![Editing and clearing LFO 1's routings on the FILTER page, step by step](docs/img/mod-edit.gif)

*Rendered by `tools/screenshots.py` from the plugin, not filmed: the white circle is where the finger goes.*

On every page with something to modulate (all but STEP SEQ and MOD), the orange triangle in the top right corner opens
the modulation sources. A blue dot on a source means it already modulates something on this page; a blue ring,
something on other pages only. Pick one, and a bar across the top asks you to tap a control: every control that source
can modulate has a blue plate over it, and one it can't is hatched over. A tap on a plate routes the source to that
control (at 25 %, or selects the routing if it's there already) and lights the plate for a moment; the selected control
keeps a green frame. On the bar, **DEPTH** sets the selected routing's depth and polarity (a double tap: 0; at 0 the
routing stays, silent) and **CLEAR** removes it; both are dimmed until you select one. **CL.ALL** removes the source's routings: the bar counts
them and asks, **THIS PAGE** (the page of the control you tapped last, or of the list you picked from) or **ALL PAGES**
(or **CANCEL**). **DONE** ends pick mode; until then you can tap more controls, and pick mode stays on when you change
the oscillator or go to another page. To edit a source's routings later, pick it again: the list outlines the source
you're editing. The plates take the tap, so the control's value doesn't move, and the Q-Links still turn the controls.
A blue dot marks every modulated control, in and out of pick mode, a green one the picked source's targets. The MOD
page lists all routings.

## The MOD page

The MOD page lists the edited scene's routings (and the global ones it plays), like the desktop Surge XT's modulation
list. They are sorted by target, in page order (OSC, MIXER, FILTER...), and then by source. Each row has its number,
its **SOURCE**, its **TARGET** and its **DEPTH**:
- **SOURCE** opens the source list. A pick re-routes the row from that source, with the same target and depth. If the
  new source can't modulate the target, or already does, nothing changes, and the line at the bottom says why.
- A tap on a **TARGET** selects the row (orange frame). Touching a row's source or depth selects it too.
- **DEPTH** is a slider from -100 % to +100 %. A double tap sets it to 0 (the routing stays, silent). The rows'
  depths are the page's Q-Links 1-7.

Under the rows:
- **NEW** opens the source list. Picking a source starts pick mode, as the triangle on the other pages does. Go to the
  page of the control you want to modulate and tap it.
- **CLEAR** removes the selected row's routing.
- **CLEAR ALL** asks first: **YES** removes every routing in the list, **CANCEL** keeps them.
- **UP** / **DOWN** show the previous / next seven rows. The count beside them says which ones are shown ("8-14 / 16").

UNDO takes back a source change, CLEAR, CLEAR ALL's YES and the question itself; depth changes are undone as any knob's.

The bar covers a few controls that can't be modulation targets (ENV / LFO's LFO buttons, FX's slot buttons) while
pick mode is on; DONE uncovers them.

**The data wheel** turns the knob, slider, fader or option field you tapped last, which has an orange ring; pushing the
wheel opens MPC's value overlay for it. Buttons and the MOD triangle don't take the wheel, so after tapping DEPTH you
can tap CLEAR or a plate and the wheel still turns DEPTH.

The Force's **UNDO** takes back each tap in pick mode, CL.ALL's included (its routings come back), and **REDO** does it
again; DEPTH turns are undone as any knob's. UNDO also takes back a double-tap reset.

## The waveform display

![The OSC page's waveform redrawing as its controls turn](docs/img/waveform.gif)

*Rendered by `tools/screenshots.py`, not filmed: the plugin drawn block by block as MPC would show it. On a Force the
sweep may arrive in fewer, larger steps, as MPC repaints.*

The OSC page's waveform is 128 columns. A VST's screen can only switch pictures drawn in advance (it can't draw), so
each column is two stacked filmstrips (as the JV-880 port draws its envelopes): one follows the highest level the cycle
reaches inside the column, the other its lowest, so what stays bright is the curve itself, steep edges included, with a
dim fill between it and zero. When the selected oscillator's type, parameters or wavetable change, the plugin renders
one new cycle of it (as Surge's own display does: one voice, without modulation), a slice per audio block, so a cycle
takes about 8 blocks (23 ms). A beam goes round the columns, a few at a time from left to right, and tells MPC about each
column it passes that no longer matches, so a new waveform sweeps across the display. At rest nothing is redrawn.

**The audio input is drawn live** while a [SurgeXXL Audio Send](#audio-input) is sending and the selected oscillator
plays it: Audio In shows the input itself (23 ms of it, through the oscillator's gain and filters), String with its
Audio In exciter and Alias with its audio buffer wave show the oscillator driven by the input. These are redrawn every
`interval_ms`, from a rising zero crossing like a scope, so a steady tone stands still. (Surge's own display shows a flat
line for Audio In.) Redrawing all the time costs some CPU; OFF stops it.

**Tap the display** to step its speed: 1, 2, 4, 8 columns per block, then OFF (nothing drawn or sent to MPC at all), and
round again. The line under it shows the speed and, counted from the last tap, the plugin's own timing: `peak` is the
most of an audio block's time the plugin has taken (its sound, the waveform and its reports to MPC), `late` how many
audio blocks came more than two block times after the one before (a likely dropout, whatever caused it). Playing the
same thing with the display OFF and on tells whether a glitch comes from the display or from the sound itself. The speed
is kept in `/sdcard/SurgeXXL/display.conf` (made the first time the plugin runs, read when an instance starts):

| Setting | Default | What it does |
|---|---|---|
| `sweep` | 2 | columns the beam passes per 128 audio frames (2.9 ms): 2 takes about 190 ms across. `0`: all at once, `off`: no display |
| `interval_ms` | 50 | at most one new cycle drawn per this many ms while a control turns, or while the input is drawn |

## Audio input

MPC gives an instrument plugin no audio input, and its mixer can't route a track into one. So SurgeXXL comes with a
second plugin, **SurgeXXL Audio Send** (an insert effect, in its own folder `L'Cronx - VST - SurgeXXL Audio Send`),
as Akai's own Mother Ducker comes with a send for its sidechain:

1. Put **SurgeXXL Audio Send** as an insert on the track SurgeXXL should hear: an audio track with its input
   monitored, a drum track, another plugin's track.
2. In SurgeXXL, use what Surge plays its audio input with: the **Audio In** oscillator (it sounds while a note is
   held, through the filters and envelopes), or the **Vocoder** (the input is the modulator, the voices the carrier),
   **Ring Modulator** or **Audio Input** effect.

On the Send's page: **SEND LEVEL** (-24 to +12 dB) into SurgeXXL; **TRACK OUTPUT**: INPUT passes the track's audio on
unchanged, SILENT mutes it so only what SurgeXXL makes of it is heard; **LINK** says whether it is sending and whether
a SurgeXXL is loaded; **INPUT LEVEL** shows the track's peak level.

Every SurgeXXL instance hears the one Send (one Send works at a time: a second shows BUSY, and takes over when the
first is removed or stops). The input reaches SurgeXXL one host block (2.9 ms) or so later, at most four blocks if MPC
runs the two plugins in a changing order. With no Send, or the Send removed, the input is silence.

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
voices costs more per note. The first device test measures it (mpc-vst-plugins `tools/bench.sh`).

## Q-Links

Each page's controls are on its Q-Link pages, 16 each, in the order of `qlinks.json`: 1-8 on the Force's eight knobs,
9-16 on the same knobs after the **KNOBS** button (the second knob bank; tapping a control also moves the knobs to its
bank). A page with more than 16 has further Q-Link pages, picked in MPC's page strip under the plugin.
Change the order with the **SurgeXXL Q-Link Map** (number the controls on a picture of each page, save
`surgexxl-qlinks.json`), then build with it as `qlinks.json`. Triggers (LOAD, SAVE, PANIC, LEARN...) are touch only.

## Building

```
git clone --recursive https://github.com/sunskiefer/SurgeXXL && cd SurgeXXL
pip install ziglang Pillow cairosvg       # plus cmake, ninja and a host gcc
./build.sh                                # -> build/package/L'Cronx - VST - SurgeXXL/
                                          #    and build/package/L'Cronx - VST - SurgeXXL Audio Send/
```
No Docker.
Releases: mpc-vst-plugins' `tools/release.py` (docs/RELEASING.md there), license `GPL-3.0-or-later`.

## Testing

`test/run_tests.sh [x86|arm|all] [--patches all|N]`:
- `test/engine_test.cpp`: every parameter answers; continuous and option round trips; every Nth patch (or all) loads
  and plays a chord with bounded output, counting the patches that had a removed FX; every FX type plays; the
  wavetables (picture numbers, a user wavetable added and rescanned); SAVE; the state restored on a second instance;
  LEARN; pick mode; the MOD list (NEW, rows by target, depth and source in place, CLEAR, CLEAR ALL, UNDO, paging). On
  x86 and as the Force build under `qemu-arm`.
- mpc-vst-plugins' `tools/host_test.c` on the whole plugin (wrapper and engine): names, set/get, option stepping by
  wheel and Q-Link, the long lists' stepping, popups, note to audio, MPC's STOP quirk, the chunk, CC Q-Links, two threads.
- `test/link_test.c`: the audio link (`src/audio_link.h`) between the Audio Send and SurgeXXL: every frame in order
  whatever order MPC runs the two in, several readers, one sender at a time, takeover of a stopped sender, cleanup.
  engine_test plays a tone sent over the link with the Audio In oscillator.
- The skin: `./build.sh --skin-only`, then `tools/skin_preview.py` (sample values) or mpc-vst-plugins'
  `tools/studio.py preview`.

## Screenshots

`python3 tools/screenshots.py [all|osc|pages|popover|browse|anim|mod|check]` (after `./build.sh --skin-only`) renders the pictures above
from the plugin itself, so they follow every change to the pages without a Force. `test/shot_host.c` (built with the
offline tests for this machine) drives the whole plugin as MPC does, from a script (load a patch, turn controls, play a
note) and reports what MPC would show: every parameter's value and display text, each waveform column as the beam
passed it. `tools/skin_preview.py` draws that with the skin's own pictures and fonts. It writes `docs/img/pages.png` (with routings
made through pick mode, `MOCK_MODS`), `docs/img/popover.png` (the pop-over's
BROWSE and VOICE), `docs/img/waveform.gif`, `docs/img/mod-pick.gif`, `docs/img/mod-edit.gif` and `docs/img/popover.gif`
(pick mode and the pop-over step by step, from storyboards: captions, a marker where the finger taps or the wheel turns), `docs/img/osc.png` (the catalog's 1280x628) and `docs/img/osc-force.png`: the OSC page pasted
into a real capture of a Force (MPC's track bar and tabs around it), a mockup of the capture at the top of this page.

`check` renders the capture's state and compares it with the capture: 99 % of the plugin's pixels are identical (the
rest: MPC antialiases text slightly differently, and the TABLE knob follows the device's own wavetable list). Two things
a rendering can't know are the device's timing line under the waveform (the capture's figures are shown) and how often
MPC repaints. When the pages change, the top image can be `docs/img/osc-force.png` until a new capture is taken.

## Credits and licences

- **SurgeXXL** (the plugin layer, the pages, the tools): L'Cronx, GPL-3.0-or-later.
- **Surge XT**: the Surge Synth Team and contributors, originally by Claes Johanson (Vember Audio), GPL-3.0-or-later
  (`third_party/surge`, see `src/VENDORED.md`), with its libraries under their own licences: the sst libraries
  (GPL-3.0, MIT), LuaJIT (MIT), SIMDe (MIT), fmt (MIT), PEGTL (MIT), Mutable Instruments' eurorack code (MIT),
  libsamplerate (BSD-2), pffft (BSD-like), tuning-library (MIT), sqlite (public domain) and JUCE 7's core, audio
  basics, audio formats and DSP modules (GPL-3.0). The factory and third-party patches and wavetables are Surge's,
  by their authors, distributed with Surge under its licence.
- **Artwork**: Valley Audio's sliders and Rogan knobs (ValleyRackFree, GPL-3.0-or-later; the Rogan knobs are Valley's
  recolouring of VCV's Component Library, CC BY-NC 4.0), VCV's CKSS switch (CC BY-NC 4.0), as in InterzoneXXL;
  LXRXXL BAZZLINE's fader box, cap and lit key by Suns Kiefer; Titillium Web and Barlow Condensed (The Barlow
  Project Authors), both SIL OFL 1.1 (`art/fonts`).
  Because of the CC BY-NC 4.0 graphics, SurgeXXL is free and must not be sold.
- **mpc-vst-plugins** (the VST2 wrapper, the skin builder): sd88me and contributors.

SurgeXXL is not affiliated with or endorsed by the Surge Synth Team or Akai Professional.
