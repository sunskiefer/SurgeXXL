# Changelog

## Unreleased
- **The patch browser reworked after its first uses on devices (Force and MPC Live III)**.
  - *The data wheel's column is framed.* The rows and the column titles are touch pads that all give the wheel the same
    parameter (`pb_nav`), and the engine steps the column touched last: SOURCE, TYPE or PATCHES has an orange frame
    (`pb_focus`; none until a pad is touched after opening). A tap on a column's title (SOURCE, TYPE, PATCHES) gives it
    the wheel without changing anything; a tap on a row still selects it. A push of the wheel hands it from SOURCE to
    TYPE to PATCHES, and on PATCHES loads the selected patch at once. The macros on BROWSE no longer take the wheel
    (VOICE's still do), so tapping one leaves the wheel on the browser.
  - *Drag to scroll.* A finger dragging over a column's rows scrolls them; the row its touch selected is taken back. The
    engine tells a drag from the wheel by time: `pb_nav` moving within 0.5 s of a pad's touch is the finger.
  - *Scroll bars.* Each column has a narrow scroll bar right of its rows, its thumb as long as the share of the list
    shown and where those rows are (two filmstrips: the thumb's top, `pb<x>_bar`, which can be dragged, and its end,
    `pb<x>_bar_end`, over it). UP / DOWN stay.
  - *Group by source.* With SOURCE All and a TYPE (or a search), the patches are grouped by source: each source's under
    a title row ("A.Liv   12") in a box (`pbp_kind_<r>`, `pbp_head_<r>`); the wheel steps over the titles. Not with
    SOURCE All, TYPE All and no search (the groups would be the SOURCE list again).
  - *Which Clarinet.* Each patch row shows, right of its name, what the lists don't say: its source (when SOURCE is All
    and the list isn't grouped) and its type (when TYPE is All) (`pbp_info_<r>`).
  - *Search, with an on-screen keyboard.* The SEARCH field over the patch list opens a keyboard over BROWSE (`vp_view`
    Keys: digits, letters, `- ' & , . _`, SHIFT for one capital or CAPS, DEL, CLEAR, SPACE, DONE; `kb_key`, `kb_text`,
    `kb_info`, `kb_shift`). The list follows the typing ("13 patches found"): every word typed must be in the patch's
    name, upper or lower case alike, within the selected source and type. X clears it. The keyboard is written to be
    used again for SAVE AS and the patch's name and notes.
  - *OPTIONS* in the header opens a panel with *Group the patches by source* and *Source and type on each patch* (both
    on at first), kept for every instance in the user folder's `browser.conf`.
  - The chosen TYPE stays chosen while SOURCE changes, wherever the source has it (stepping SOURCE with the wheel
    through a source without Leads lost Leads). The patch count beside the search is the number of patches ("131").
  - New parameters (appended): `pb_nav`, `pb_push`, `pb_focus`, per column `pb<x>_tap_1`..`7`, `pb<x>_head`,
    `pb<x>_bar`, per patch row `pbp_kind_<r>`, `pbp_head_<r>`, `pbp_info_<r>`, `pb_find`, `pb_find_state`,
    `pb_find_open`, `pb_find_clear`, `pb_opts_tap`, `pb_opts`, `pb_group`, `pb_info`, `kb_key`, `kb_text`, `kb_info`,
    `kb_shift`, `pb<x>_bar_end`. Changed (not released yet): `vp_view` has Keys, `pb<x>_sel` is the lit row only (the
    engine's; the rows are no longer its radio buttons). `tools/panel_art.py` `vp_pads()` makes the pads, the scroll
    bars and the pictures the engine shows, once for every page. `tools/screenshots.py popover` and `browse` show the
    grouping, the frame, the keyboard and a search.
  - To check on a device: that a pad's touch (a film knob whose Mouse Down is a Toggle Switch on its `Tap` handle)
    sends its trigger and still lets MPC turn it by dragging and by the wheel; how far a drag scrolls (`kDragRows`,
    1:1 if MPC's drag is ~250 px for the whole range); that a drag on the scroll bar's thumb scrolls (it doesn't take
    the focus); a push of the wheel on a pad (Enter Pressed, `Push` handle); that a touch on a BROWSE macro leaves the
    wheel on the browser.
- **The VOICE / PATCH pop-over, from every page.** An orange triangle in the top left corner of every page opens a
  pop-over over the whole page (the triangle or CLOSE closes it). Its header has two tabs, the loaded patch's name,
  REVERT and CLOSE; the 8 macros (the patch's names for them, knob, value) are along the bottom of both sub-pages.
  **BROWSE** is a patch browser in three lists, seven rows each: SOURCE (All, Factory, User, and each of the 32
  third-party authors), TYPE (All, then the types that source has, from Surge's patch folders: Basses, Leads, Pads...)
  and the patches of that source and type, with "22-28 / 65" and UP / DOWN per list. It opens on the loaded patch's
  source and type. A tap on a patch selects it and loads it once the selection has rested 0.3 s; the data wheel steps
  through a list after a tap on one of its rows, past the rows shown too (they scroll), and loads only where it stops.
  REVERT puts back the sound from before the first patch loaded since the pop-over opened. **VOICE** has the edited
  scene (A / B), Scene Mode, Split Point, Play Mode, Poly Limit, Portamento, Bend Up / Down, Volume and PANIC. The
  PATCH page stays as it was. The pop-over stays open over the next page (the plugin can't tell a page change), and the
  page's Q-Links stay the page's: MPC binds them when the instance is inserted (TODO: a MACROS Q-Link page). New
  parameters (appended): `vp_open`, `vp_close`, `vp_page`, `vp_view`, `vp_shown`, `vp_back`, `vp_revert`, per list
  `pbs_`/`pbt_`/`pbp_<row>`, `_sel`, `_up`, `_dn`, and `pb_pos`. `tools/panel.py` `vp_corner()` puts it on every page;
  `tools/panel_art.py` draws its two pictures once and shares its controls' images and definitions between the pages,
  and tells a key on the page from the same key in the pop-over (PATCH's macros, scene, play mode) by layout order.
  `tools/screenshots.py popover` renders `docs/img/popover.png`, and `browse` `docs/img/popover.gif`: the browser used
  step by step as `mod`'s storyboards (a type and a patch tapped, the data wheel stepping past the rows, REVERT, VOICE,
  CLOSE; a ring for the wheel, an orange caption bar). REVERT also puts back the browser's selection from before the
  browsing (it kept the first patch tried lit, beside the reverted sound); SOURCE and TYPE stay where you browsed. Not yet tried on a device: whether a tap on a browser
  row gives it the data wheel (the rows are radio buttons that take MPC's focus).
- **Formula LFO patches no longer crash an aarch64 build.** Surge's LuaJIT CMake didn't pass DynASM the byte order, so
  LuaJIT's aarch64 interpreter decoded every bytecode's operands as big-endian and crashed in the first Formula LFO:
  the offline tests on an aarch64 machine every time, and the 64-bit MPCs' build (`build/arm64`) as well. The Force's
  32-bit ARM interpreter doesn't depend on it. Fixed as LuaJIT's own Makefile does it (src/VENDORED.md, change 5).
  The generated interpreter (`lj_vm.S`) now also depends on that flag: in a cross build it didn't, so `build/arm64`
  kept the old interpreter and a Live III still crashed on loading a Formula LFO patch. `test/run_tests.sh arm64` runs
  the 64-bit device binary's tests (natively on an aarch64 machine, else under qemu-aarch64); `--patches all` loads
  every patch without a crash.
- **The offline tests after the patch loads start from Init.** They ran on whatever patch the load tests' stride left
  loaded, and failed after `--patches 10` (that patch's own routings and sound).
- **The README shows pick mode step by step.** `tools/screenshots.py mod` renders two animations from the plugin, with
  a caption per step and a white circle where the finger taps: `docs/img/mod-pick.gif` (routing LFO 1 to Pitch and
  Shape from the OSC page, DEPTH, DONE) and `docs/img/mod-edit.gif` (on FILTER: LFO 1 picked again, a routing selected
  and turned negative, CLEAR, CL.ALL's question, THIS PAGE). `pages.png` now has a dozen routings besides the patch's
  (`MOCK_MODS`, made through pick mode as a hand would), so the pages show their blue dots and MOD a full list.
- **The MOD list is in page order.** Surge numbers its global and FX parameters first, so a list sorted by parameter
  number started with FX and Portamento; it is now sorted by Surge's control group (oscillators, mixer, filters,
  envelopes, LFOs, FX, then PATCH's), then parameter.
- **The MOD page is a modulation list.** Routings are now made from the pages themselves, so MOD lists the edited
  scene's routings, like the desktop Surge XT's list, seven rows at a time, sorted by target (page order), then source.
  Each row: its number, SOURCE (an option field that opens the source list; a pick re-routes the row at the same depth
  and target, and is refused with a message if that source can't modulate the target or already does), TARGET (a tap
  selects the row: an orange frame), and DEPTH as a horizontal slider (-100..+100 %, blue from the centre, value beside
  it; a double tap: 0). Touching a row's source or depth selects it too. Under the rows: NEW (the source list; a pick
  starts pick mode, and the target is tapped on its page), CLEAR (the selected row), CLEAR ALL (asks: YES / CANCEL),
  a line saying what was done (or pick mode's prompt), and UP / DOWN with "1-7 / 16". The Q-Links are the seven rows'
  depths. A source change, CLEAR, CLEAR ALL and its answers are steps of MPC's UNDO, as pick mode's taps. The SCENE
  buttons, ROUTING, LEARN and the old single-routing view are gone from MOD (SCENE is still on PATCH). New parameters
  (appended): `mod_pick_src_5` (NEW's list), per row `ml_row_<r>`, `ml_num_<r>`, `ml_src_<r>`, `ml_tgt_<r>`,
  `ml_depth_<r>`, and `ml_sel`, `ml_up`, `ml_down`, `ml_pos`, `ml_info`, `ml_clear`, `ml_clear_all`, `ml_ask`, `ml_yes`,
  `ml_no`; the old MOD parameters stay (append-only) but aren't on a page. `tools/panel_art.py` draws the new
  horizontal slider (`hslider`), the row selection (a `seg` with `look="select"`), a popup drawn as a button
  (`face=`) and option fields that hide with their row (`field="row"`).
- **Modulation from every page, without going to MOD.** An orange triangle in the top right corner of every page with
  something to modulate (OSC, MIXER, FILTER, ENV / LFO, FX, PATCH) opens every modulation source, in large cells
  grouped as MIDI, macros, envelopes, voice LFOs, scene LFOs, random/MPE and CC/keys. A blue dot on a source's cell says
  it modulates something on this page, a blue ring that it modulates something on other pages only. Picking one puts
  the page in pick mode: a bar across the top says "LFO 2: tap a control", and every control the source could modulate
  gets a blue tap plate; one it can't modulate (an FX parameter from a voice LFO, a slot the oscillator type doesn't
  use) is hatched over instead, and a tap there does nothing. A tap on a plate makes the routing at 25 % (or selects it,
  if it is there already) and lights the plate for a moment; the selected routing's control keeps a green frame. On the
  bar, DEPTH sets its depth and polarity and CLEAR removes it; both are dimmed until a routing is selected. CL.ALL asks
  whether to remove the source's routings on this page or on all pages (the bar counts both, "2 on FILTER, 3 in all"),
  or CANCEL. DONE, apart at the right, ends pick mode. Pick mode can route several targets in a row, on several pages,
  and the source being edited has a green outline in the list; picking it, or any source in use, again starts over with
  nothing selected. The plates take the tap, so the control's own value never moves, and the Q-Links still turn the
  controls. Every modulated control has a blue dot, also outside pick mode, and the picked source's targets a green one.
  The bar is 70 px tall with a 60 px DEPTH knob, and starts at x 176, left of FILTER's Drive. In pick mode it covers
  some controls that aren't targets (ENV / LFO's LFO buttons, FX's slot buttons, MIXER's fader names) and takes the
  taps there. One description (`tools/panel.py` `mod_corner()`) builds the triangle and the bar on every page, and the
  build fails if they would cover a modulation target. The engine reports the marks with the rest of the page (`mm_<key>`, one per control
  showing a continuous Surge parameter; `msrc_<n>`, one per source); each page's list is a parameter of its own
  (`mod_pick_src`, `mod_pick_src_<page>`), and the engine learns which list is open from mpc-vst-plugins' new
  `mpc_engine_popup()`. Tried on a Force (2026-12-01/02, the OSC page): a marked source couldn't be picked (the mark, a
  picture over the cell, took the tap), now each marked cell is a button of its own.
- **DEPTH can go through 0.** Surge deletes a routing whose depth is set to exactly 0, so DEPTH turned to 0 (the data
  wheel, MPC's value overlay) lost the routing and its selection, and the overlay could never reach a negative depth
  (seen on a Force, 2026-12-02). 0 now keeps the routing at a silent +0.0 %; only CLEAR removes one. On MOD too.
- **The data wheel shows what it turns, and only turns knobs, sliders, faders and option fields.** A tap gives MPC's
  focus to a control, which the data wheel then turns, but the skin's focus ring was transparent (the framework's spans
  the whole slot, NOTES), and every button took the focus too: on a Force (2026-12-02) a push of the wheel after a tap
  on the MOD triangle opened the list again, which the wheel can't step through. Now an orange ring around the
  control's own art shows the focus (under the control, just outside its art: on top, it took the touches, and a
  focused knob could not be dragged again, a Force, 2026-12-03), and buttons, the MOD triangle and the pick mode bar's buttons never take it, so a
  tap on CLEAR or DONE leaves the wheel on DEPTH and a wheel turn never fires a button (`tools/panel_art.py`
  `FOCUS_RING`).
- **The Force's UNDO takes back pick mode's taps and a double-tap reset.** MPC's UNDO puts back what a tap or a Q-Link
  changed, but not what the plugin changes itself (seen on a Force, 2026-12-02: UNDO of a double-tap reset left the
  value at its default). Every tap in pick mode (a source, a plate, CLEAR, CL.ALL and its answers, DONE) is now a step
  the plugin can take back: one UNDO brings an accidental CL.ALL's routings back, with the question and the selection as
  they were, and REDO does it again. DEPTH was MPC's own already. The wrapper does the same for a double-tap reset:
  UNDO brings the value from before it back. On a Force (2026-12-02) UNDO did not remove a routing at first: the
  log of every set of a pick mode parameter (`surgexxl.log`, "undo:" lines, kept) showed that MPC sent nothing, as the
  plugin had reported each tap back at 0, the value UNDO would set. Now each tap leaves its button, list or plate at the
  other of two rests (0 and 0.25; a list or plate 0 and a last option with no cell), so UNDO always has a change to
  send; the wrapper's double-tap reset does the same. The pick mode buttons send one 1 per tap (the framework's Toggle
  Switch action sent a second one, a second UNDO step). UNDO of routings works on a Force (2026-12-02). The extra
  option first made every other tap on a plate pick the next control (the plates' button group was still one short,
  so MPC sent a value between two options); the build now checks every radio button group against its parameter.
- **Double tap a knob or slider to reset it**, to Surge's own default for that parameter (the one Surge's double click
  and a DAW's reset use): a cutoff, a level, an envelope stage, an FX parameter. MPC's value overlay, which a double
  tap opened until now, still opens with Enter; the wavetable, patch and mod routing numbers keep it on
  a double tap too, since a default means nothing there. Built on mpc-vst-plugins' new `"double_tap": "reset"`; the
  plugin's own controls (step values, loop points, macros, mod depth) go back to theirs (0, 1-16, 0, 0). Works on a
  Force (2026-12-01). A preference for what a double tap does will come with a preferences page.
- **Q-Links use the Force's KNOBS button.** A Q-Link page now holds 16 Q-Links, as MPC's own: knobs 1-8 on the first
  knob bank and 9-16 on the second, which the KNOBS button (or a tap on a control) switches to. Until now every page held
  only 8, so KNOBS had nothing to switch to and every extra 8 needed a tap on the page strip. The order of your Q-Link
  Map is kept: OSC fits on one page, and the others need about half as many pages (MIXER 3, FILTER 2, ENV / LFO 2,
  STEP SEQ 2, FX 2, PATCH 2). The Q-Link Map shows the banks.
- **Audio input, with the new SurgeXXL Audio Send.** MPC gives an instrument plugin no audio input, so the package now
  has a second plugin, an insert effect: put it on a track and SurgeXXL hears that track, for the Audio In oscillator,
  the Vocoder, the Ring Modulator and the Audio Input effect (all in Surge, silent until now). Its page has the send
  level, whether the track's own audio goes on (INPUT) or is muted (SILENT), the link's state and the input level.
  The two plugins share a ring of audio in RAM (`src/audio_link.h`, after OsTirusMPC's Audio Send): every SurgeXXL
  instance can listen, one Send sends at a time, and the reader keeps a small lag that grows by a block on an underrun,
  since MPC runs plugins in no fixed order (one block, 2.9 ms, normally; at most four). `test/link_test.c` checks the
  link; engine_test plays a tone sent through it.
- **The waveform display shows the audio input**, live, while a Send is sending and the selected oscillator plays it
  (Audio In; String with the Audio In exciter; Alias with the audio buffer wave): the display oscillator runs on the input
  SurgeXXL got (kept for ~190 ms), redrawn every `interval_ms` from a rising zero crossing, so a steady tone stands
  still. Audio In shows 23 ms of the input through its gain and filters; Surge's own display has a flat line there.
- **Value pop-overs.** MPC cuts a value text too wide for its box ("Inharmo...", "Constant..."), so when a control is
  set to a value MPC would cut, the whole text pops up over it for a second, at the same size. It works on every MPC,
  with or without Q-Link OLED displays. It covers the OSC sliders (Twist's engines, String's exciters and balance, Sine's
  shapes), the filters' subtypes ("Moderate Saturation", "4 Stages Soft Clip") and the FX parameters ("BBD 1024
  Stages", "Arp Combs Only"); the other pages' values all fit. A list of which at least half the values are cut
  (Twist's engines, most filter subtypes) pops up for every value, so turning through it doesn't flicker between a
  pop-over and none. The engine knows what MPC cuts from Titillium's character widths and the boxes' room
  (`src/value_fit.inc`, written by `tools/panel_art.py`). `tools/skin_preview.py` now draws live text as MPC does:
  narrowed to 70 % if need be, then cut with "...", so the pictures show what a Force shows.
- **The README's pictures are rendered from the plugin** (`tools/screenshots.py`): the eight pages with a factory patch
  loaded, an animation of the live waveform, and the OSC page in a Force's frame. `test/shot_host.c` drives the whole
  plugin as MPC does and reports what MPC would show; `tools/skin_preview.py` draws it as MPC does (pictures at their
  own size, values rounded half up, left/right-justified text 5 px in), 99 % of pixels identical to a capture from a
  Force. `tools/gen_params.py` no longer rewrites unchanged sources, so a build doesn't recompile the engine each time.
- **Bigger lettering, sized for the Force's ~215 ppi screen** (measured with the new `tools/text_audit.py`: every
  piece of text's letter height in mm on the screen, and the room it has). The lettering drawn into the skin is now
  Barlow Condensed SemiBold (as tall as Titillium's letters in ~23 % less width; MPC's own live text stays Titillium).
  Headers are 24 px on every page, popup lists 28 px (fitted to their buttons), and each popup field's selected
  option as big as that popup's longest option allows (MPC height 37-46; was 22; "Polyphonic Aftertouch" and "Channel
  Aftertouch" show as "Poly Aftertouch" and "Ch. Aftertouch"). Value texts are shorter, so they can
  be drawn bigger: no trailing zeros, at most 4 significant digits, kHz from 1000 Hz, "st" / "ct" for semitones /
  cents. Every page is laid out anew, with about twice the letter height (values 1.3-1.5 mm, names and option buttons
  1.5-1.9 mm, the wavetable and patch names 2.2 mm): the OSC sliders 100 px apart with two-line names; the mixer's
  keys, labels and route buttons bigger; the two envelopes one above the other; the FX parameter names in two lines.
- **The OSC page draws the selected oscillator's waveform live**, for every type (Classic, FM, String...), not only a
  still of the wavetable: one cycle as its parameters and table are set, the morph position included, rendered as
  Surge's own display renders it, a slice per audio block. MPC can only switch pictures drawn in advance, so the display
  is 128 columns of two stacked filmstrips each (a column's highest and lowest level: the curve stays continuous, steep
  edges included); a beam hands MPC the columns that changed, a few at a time from left to right, so a new waveform
  sweeps across it. At rest it costs nothing. **Tap the display** to step its speed (1, 2, 4, 8 columns a block, OFF);
  the line under it shows the speed and the plugin's own timing since the tap (its peak share of an audio block, late
  blocks), to tell a display glitch from a sound one. The speed is kept in `/sdcard/SurgeXXL/display.conf`.
  The 761 wavetable stills are gone from the skin (78 MB less for MPC to decode). 256 new hidden parameters (Wave Top
  and Wave Bottom 1-128) at the end of the list.
- **Fixed: the OSC page's Pitch knob crept upwards as it turned** (seen on a Force). Its filmstrip is 94 frames (the
  130 px knob would pass MPC's 16384 px limit at 128), but it was tagged as 93, and MPC cuts a strip into height /
  numFrames, so each step drew 1.4 px lower in the strip. Strips other than the stock 128-frame ones now carry their
  real frame count. Pitch was the only knob affected.

## 0.2.0
- **Fixed: SurgeXXL loaded nothing (or took MPC down when a track switched to it) on every Force.** MPC's service runs
  with no `HOME` variable, and Surge's start-up asked for the home folder before anything else, so no instance could
  ever be made: the crash log said `create: exception The environment variable HOME is unset or empty`. Surge now never
  looks there (the plugin has its own user folder, `/sdcard/SurgeXXL`). Every offline test (x86, and the Force binary
  under an ARM emulator) now runs with no HOME as MPC does; the old code fails it with the Force's exact log line.
- Built with mpc-vst-plugins at sunskiefer 3845bea: the Q-Link / automation UpdateDisplay fix (#486-#489) and the
  installer's escaped L'Cronx name.
- The whole library stays in (every factory and third-party patch and wavetable). The package is big (about 450 MB
  unpacked): install it on its own, not in a batch with other plugins (see the release notes).

## 0.1.3
- Packed under **L'Cronx**: the plugin folder is now `L'Cronx - VST - SurgeXXL` and MPC lists the maker as L'Cronx. Nothing else
  changed from 0.1.2. If you installed 0.1.2, run its `uninstall.sh` first (copy out anything you saved inside the plugin
  folder), then install 0.1.3. The installer handles the ' in the folder name.

## 0.1.2
- Q-Links in the order of your SurgeXXL Q-Link Map (qlinks.json): MIXER's mute, solo and route rows on their own
  Q-Link pages with Ring 1x2 / 2x3 included, FILTER's types and subtypes beside their filter, the envelope shapes on
  ENV / LFO 4, FX On and Type first on FX, the patch browser off PATCH's Q-Links (touch only).
- Still crashing on LOAD on a Force after 0.1.1, so this version brings its own crash log: `/sdcard/SurgeXXL/surgexxl.log`
  gets a line per instance, LOAD (and how long it took) and state restore, and, if MPC is about to go down, the
  signal, where in the plugin it happened and the plugin's return addresses on the stack. The library keeps its symbol
  table (no debug info) so those addresses name functions.
- Hardening around LOAD: the load thread has an 8 MB stack and its own signal stack; no exception can leave the
  plugin (each entry point and the load catch, log and carry on).

## 0.1.1
- Fixed: LOAD crashed the Force ("Your Force recovered from an internal error"). Surge loads a patch on its own
  thread, and while it ran MPC read every value and value text again (the LOAD press refreshes the pages), played
  notes and moved Q-Links into the half-loaded patch. The plugin now loads on its own thread and nothing else touches
  the synth until it is done: the sound is silent for the moment of the load, the pages keep their last values and
  show "Loading...", and notes and Q-Link moves in that moment are dropped. A new offline test does what MPC does
  during a load (reads every page, plays notes, moves Q-Links) and runs clean under ThreadSanitizer (the old code:
  322 races).

## 0.1.0
- Surge XT 1.3.4's engine (the Surge Synth Team) as an MPC OS VST2 instrument for the Force, built headless for its
  32-bit ARM (Cortex-A17, NEON) with zig; Spring Reverb left out (a patch using it loads with that slot off), MTS-ESP off, Lua formula modulators interpreted (no JIT).
- Eight pages in InterzoneXXL's look (Valley sliders and Rogan knobs, VCV switches) with LXRXXL BAZZLINE's mixer
  faders and lit keys: OSC, MIXER, FILTER, ENV / LFO, STEP SEQ, MOD, FX, PATCH. Pages follow the edited scene and the
  selected oscillator, LFO and FX slot; oscillator and FX parameter names change with the type (Surge's own names).
- Every factory and third-party patch (3008) and wavetable (761); a picture of each shipped wavetable; your own
  patches (SAVE as SurgeXXL NNN) and wavetables (RESCAN) in /sdcard/SurgeXXL, first in the lists.
- Modulation: browse the scene's routings, pick a source, LEARN a target by touching any control, depth, clear.
- The 8 macros with the patch's names; polyphony limit 2-32; RMXXXL's brickwall limiter on the output (-0.3 dBFS).
- The whole sound in the MPC project (Surge's patch, every LFO's steps, the page selections), through mpc-vst-plugins'
  wrapper with a 4 MB state chunk (tools/wrap_chunk.py, offered upstream: docs/UPSTREAM.md).
- Q-Links: 8 knobs per Q-Link page, from qlinks.json (the SurgeXXL Q-Link Map's format, as BAZZLINE's).
- Offline tests: the engine (patches, FX types, wavetables, save, state, learn) and mpc-vst-plugins' host test, on x86
  and as the Force build under qemu-arm. Found and fixed offline: a 32-bit build without 64-bit file offsets lists no
  folders on filesystems with large inode numbers.
