# SurgeXXL user guide

For SurgeXXL 0.3.1 on the Akai Force and MPC. By L'Cronx.

- [1. Install and load](#1-install-and-load)
- [2. Getting around](#2-getting-around)
- [3. Patches](#3-patches)
- [4. MPE](#4-mpe)
- [5. The sound pages](#5-the-sound-pages)
- [6. Your own patches and wavetables](#6-your-own-patches-and-wavetables)
- [7. If something is wrong](#7-if-something-is-wrong)

## 1. Install and load

1. Download the zip from the [latest release](https://github.com/sunskiefer/SurgeXXL/releases/latest). Take the `armv7` zip for Gen 1 (Force, MPC One, Live, Live II, X, Key 61) or the `aarch64` zip for Gen 2 (MPC Live III, XL, One G2, Key 37 G2). The steps are on that page.
2. Install SurgeXXL **on its own**, not together with other plugins. It needs about 450 MB.
3. When MPC has started again, add **SurgeXXL** to a plugin track.

Updating keeps your own patches and wavetables.

## 2. Getting around

- **Tabs:** the eight tabs are at the bottom of the screen. Press a tab again for its next page: PATCH goes PATCHES, MACROS, VOICE.
- **Q-Links:** they follow the page you are on. A page with more than eight controls has more than one set; press the tab again for the next one. Hold **KNOBS** and choose **SCREEN** if they don't follow.
- **Data wheel:** tap a screen that has no knob (a wavetable, a patch, SUB, ROUTING) and turn the wheel.
- **Lists:** a screen with a small arrow opens a list. Tap your choice.
- **SCENE A / B:** a patch has two halves, each a complete synth. The pages show the one that is lit.

## 3. Patches

![The patch browser](img/guide/patches.jpg)

Tap a patch, press `<` `>` or turn the data wheel. **It loads by itself** a third of a second after you stop: the sound fades out and the new one fades in. Keys you press while it loads play when it is there.

| Key | What it does |
| --- | --- |
| **FACTORY, 3RD PARTY, MPE, USER, FAV** | The five lists |
| **FOLDER** | Shows the folders with their number of patches. Tap one to open it |
| **PAGE UP / PAGE DN** | The next 14 |
| **FLD < / FLD >** | The folder before or after |
| **A - Z** | Jumps to the next first letter |
| **LOAD** | Loads the chosen patch again, at once |
| **SAVE** | Saves the sound as it is now, in USER |
| **FAV** | Adds the chosen patch to FAV, or takes it out |
| **INIT PATCH** | A plain sound to start from |

![The folders](img/guide/folders.jpg)

`<` `>` and LOAD are also on the OSC and MACROS pages.

**SAVE** never writes over anything. The name is the patch you started from and a number: `Lead Sky - SurgeXXL 001`, `002` and so on.

## 4. MPE

With MPE every note can bend, slide and be pressed on its own, up to 15 at a time within the patch's own voice limit. Two notes of a chord can move in different directions.

![The MPE patches](img/guide/mpe-patches.jpg)

The **MPE** list on the PATCH page has 82 patches made for it. Other patches work too: pitch always bends, and with the tablet you choose what the sides of a pad move.

The Force's own pads send no sideways or up and down movement. So there are two ways to play MPE:

### With a tablet

You need [Force Virtual Controller for Android](https://github.com/sunskiefer/mpc-virtual-controller-app/releases/latest) 1.0.9 or later.

![The app's MPE window](img/guide/mpe-window.jpg)

1. Load SurgeXXL on the track you play and put the Force in **NOTE** mode.
2. In the app, hold **SHIFT** and press the **left arrow**. The MPE window opens and shows the loaded patch's name.
3. Turn **MPE ON** and press **DONE**.
4. Press a pad on the tablet and slide without lifting:

| Slide | What it does |
| --- | --- |
| **Stay in the middle** | The note |
| **Up / down** | Pitch up / down, as far as PITCH BEND is set |
| **Left / right** | What you chose for that side |
| **Diagonal** | Both together |

**Choose what the sides move:** tap the left or the right side in the MPE window, then pick cutoff, resonance, drive, detune, wave, FM level, vibrato, volume, noise, filter envelope, feedback, balance, ring or release. Set how far it goes, and up or down. Grey ones are not used by the loaded patch. **AS THE PATCH** leaves it as the patch was made.

Your choice is kept in the MPC project. SAVE does not put it in the patch.

### With an MPE controller

1. Turn MPE on in the controller, so that it tells SurgeXXL. Most do this when you switch their MPE mode on.
2. On a MIDI track, choose the controller as the input (all channels) and **MPE In** as the output.

This way in follows the MPE standard. It is checked in the offline tests only, not yet with a real controller.

### Recording it

- **From the tablet:** turn **RECORD TO MIDI TRACK** on in the app. On a MIDI track choose **MPE Pads** as the input (all channels) and **MPE In** as the output, then record. The track SurgeXXL is on must not listen to MPE Pads, or notes can sound twice.
- **From a controller:** record the MIDI track above.

**More than one SurgeXXL in the project?** MPE plays the one you loaded a patch in last.

## 5. The sound pages

### OSC

![OSC](img/guide/osc.jpg)

Pick oscillator **1, 2 or 3**, then its **TYPE**. The seven knobs at the bottom change their names with the type.

For Wavetable and Window: `<` `>` is the next table, `<<` `>>` the next folder. Or tap the screen and turn the data wheel. **RESCAN** finds wavetables you have just copied over.

**Audio In** makes no sound: MPC does not send audio into an instrument.

### MIXER and SCENE

![MIXER](img/guide/mixer.jpg)

The level of each oscillator, the two ring modulators and the noise, with MUTE and SOLO. **FLT 1, BOTH, FLT 2** choose the filter it goes to.

![SCENE](img/guide/scene.jpg)

How the oscillators modulate each other (FM), the noise colour, drift, and the scene's volume, pan and width.

### FILTER

![FILTER](img/guide/filter.jpg)

Two filters. **ROUTE** is how they are connected, **SHAPER** and **DRIVE** the distortion between them, **SUB** the filter's variation. **LINK** gives filter 2 the resonance of filter 1. **OFFS** makes filter 2's cutoff follow filter 1's.

### ENV and LFO

![ENV](img/guide/env.jpg)

The envelopes of the volume and of the filters. **A SHP, D SHP, R SHP** bend the curves.

![LFO](img/guide/lfo.jpg)

**LFO 1-3** run for each note, **S-LFO 1-3** once for the whole scene. The lower row is the LFO's own envelope.

### STEP SEQ

![STEP SEQ](img/guide/stepseq.jpg)

Sixteen steps for the LFO that is lit. It plays when that LFO's SHAPE is Step Seq. **START** and **END** set the loop.

### MOD

![MOD](img/guide/mod.jpg)

What moves what.

- **See what a patch uses:** tap ROUTING and turn the data wheel.
- **Make a new one:** turn past the last one to NEW, choose a SOURCE, press **LEARN**, touch the control you want moved on any page, then set DEPTH.
- **Remove one:** show it and press **CLEAR**.

### FX and FX SLOTS

![FX](img/guide/fx.jpg)

Choose the slot, the effect, and turn it **ON**. The twelve knobs change with the effect. **CHAIN** switches groups of effects off.

![FX SLOTS](img/guide/fxslots.jpg)

All 16 slots: four on scene A, four on scene B, four sends, four on everything. The knobs are the send and return levels.

### MACROS and VOICE

![MACROS](img/guide/macros.jpg)

Eight knobs that the patch's maker set up, with the names they gave them.

![VOICE](img/guide/voice.jpg)

- **PLAY MODE:** ST is single trigger (the envelope doesn't start again on tied notes), FP is fingered portamento (it only glides on tied notes).
- **SCENES:** one scene, both together, or split over the keyboard at SPLIT.
- **POLY:** the most notes at once. Lower it if the Force runs out of power.
- **PANIC:** stops every note.

## 6. Your own patches and wavetables

They are in a `SurgeXXL` folder next to the `Synths` folder it is installed in, usually `/sdcard/SurgeXXL` on Gen 1.

| What | Where |
| --- | --- |
| Patches from Surge XT (`.fxp`) | `SurgeXXL/Patches` |
| What SAVE makes | `SurgeXXL/Patches/SurgeXXL` |
| Wavetables (`.wt`, `.wav`) | `SurgeXXL/Wavetables` |

Patches you copy over appear in USER after you load SurgeXXL again. For wavetables press RESCAN.

## 7. If something is wrong

| What | Try |
| --- | --- |
| **The Q-Links only work on the first pages** | That was a fault in 0.3.0. Install 0.3.1 |
| **The Q-Links don't change with the page** | Hold KNOBS and choose SCREEN |
| **Sliding on the tablet does nothing** | Turn MPE on in the app (SHIFT + left arrow), and load a patch in the SurgeXXL you play |
| **A side of the pad does nothing** | Choose something for it that isn't grey |
| **Notes sound twice while recording** | The track SurgeXXL is on must not listen to MPE Pads |
| **It crackles** | Lower POLY on the VOICE page, or switch effects off on FX |
| **A note hangs** | PANIC on the VOICE page |

Anything else: [open an issue](https://github.com/sunskiefer/SurgeXXL/issues).
