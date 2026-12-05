#!/usr/bin/env python3
"""The single source of SurgeXXL's parameter list: writes params.json (for mpc-vst-plugins' gen_vst.py),
src/param_table.inc (how the engine binds each key to Surge) and src/param_ids.h (P_<KEY> index constants).

    python3 tools/gen_params.py

MPC stores automation and saved values by parameter INDEX, so this list is append-only: never reorder, rename a key or
remove a parameter that has shipped, and never change the number of options of a shipped option list.

Most controls are Surge's own parameters for what the pages are showing: the edited scene (A/B, Surge's own "Active
Scene"), the selected oscillator, LFO and FX slot. Their option lists and labels come from Surge itself
(tools/surge_facts.json, dumped from the vendored engine by test/dump_facts.cpp), so a value means here what it means
in Surge XT. Binding patterns (src/engine.cpp, resolve()):
    %s  the edited scene's letter (a/b)      %o  the selected oscillator (1-3)
    %l  the selected LFO's Surge index (0-2 voice LFOs 1-3, 6-8 scene LFOs 1-3)
    %x  the selected FX slot's Surge storage number (fx1..fx16, in Surge's slot order)
"""
import io
import json
import os

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FACTS = json.load(open(os.path.join(ROOT, "tools", "surge_facts.json")))
SURGE = {p["storage"]: p for p in FACTS["scene"] + FACTS["global"] if "storage" in p}

# FX types SurgeXXL leaves out: Spring Reverb (Surge's own CMake flags it as not working in 32-bit Linux builds). A
# patch that uses it loads with that slot off. Surge's own type numbers (fx_type_names in SurgeStorage.h).
REMOVED_FX = {"Spring Reverb": 27}
FX_TYPES = [(i, t["name"]) for i, t in enumerate(FACTS["fx_types"]) if i not in REMOVED_FX.values()]
FX_SLOT_NAMES = ["A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4", "S1", "S2", "S3", "S4", "G1", "G2", "G3", "G4"]
LFO_NAMES = ["LFO 1", "LFO 2", "LFO 3", "S-LFO 1", "S-LFO 2", "S-LFO 3"]
MIX_CHANNELS = [("o1", "Osc 1"), ("o2", "Osc 2"), ("o3", "Osc 3"), ("r12", "Ring 1x2"), ("r23", "Ring 2x3"),
                ("noise", "Noise")]
MIX_SURGE = {"o1": "o1", "o2": "o2", "o3": "o3", "r12": "ring12", "r23": "ring23", "noise": "noise"}
PLAY_MODES = ["Poly", "Mono", "Mono ST", "Mono FP", "Mono ST+FP", "Latch"]   # Surge's 6, short for the buttons
MOD_SOURCES = FACTS["mod_sources"][1:]          # Surge's modsources after "Off" (index = Surge's number - 1)
# the two longest, shortened so the MOD page's SOURCE field can show every name whole at a readable size
MOD_SOURCES = [{"Polyphonic Aftertouch": "Poly Aftertouch", "Channel Aftertouch": "Ch. Aftertouch"}.get(n, n)
               for n in MOD_SOURCES]


def factory_patches():
    data = os.path.join(ROOT, "third_party", "surge", "resources", "data")
    n = 0
    for top in ("patches_factory", "patches_3rdparty"):
        for _, _, files in os.walk(os.path.join(data, top)):
            n += sum(1 for f in files if f.lower().endswith(".fxp"))
    return n


# The browse lists' ranges: exactly the shipped patches and wavetables, so every value of the knob is a real entry
# (mpc-vst-plugins' stepping of a long list assumes that). The user's own come FIRST in the browse order
# (src/engine.cpp), so the knob always reaches them; with user files added, the last shipped entries are reached with
# the < > / FOLDER / CAT buttons.
MAX_PATCHES = None
MAX_WT = None


def wt_pictures():
    """the factory and third-party wavetables that get a picture (tools/wt_art.py draws them in this order)"""
    data = os.path.join(ROOT, "third_party", "surge", "resources", "data")
    out = []
    for top in ("wavetables", "wavetables_3rdparty"):
        for d, _, files in os.walk(os.path.join(data, top)):
            for f in files:
                if f.lower().endswith((".wt", ".wav")):
                    out.append(os.path.relpath(os.path.join(d, f), data).replace(os.sep, "/"))
    return sorted(out, key=lambda s: s.lower())


def surge(storage):
    p = SURGE[storage]
    return p


def cont(key, name, pattern, **kw):
    """a continuous Surge parameter, 0..1 as Surge's own normalised value; the value text is Surge's"""
    p = {"key": key, "name": name, "min": 0.0, "max": 1.0, "default": 0.0, "dynamic_display": True,
         "bind": ["cont", pattern]}
    p.update(kw)
    return p


def opt(key, name, pattern, labels=None, values=None, **kw):
    """a Surge int parameter as an option list: option i sets Surge's value values[i]"""
    sp = surge(pattern.replace("%s", "a").replace("%o", "1").replace("%l", "0").replace("%x", "1"))
    if values is None:
        values = list(range(sp["min"], sp["max"] + 1))
    if labels is None:
        labels = [sp["opts"][v - sp["min"]] for v in values]
    assert len(labels) == len(values)
    p = {"key": key, "name": name, "options": labels, "default": values.index(sp["def"]) if sp["def"] in values else 0,
         "bind": ["int", pattern, values]}
    p.update(kw)
    return p


def onoff(key, name, pattern, **kw):
    p = {"key": key, "name": name, "options": ["Off", "On"], "default": 0, "bind": ["bool", pattern]}
    p.update(kw)
    return p


def intrange(key, name, pattern, lo, hi, **kw):
    """a Surge int parameter as a whole number lo..hi (the value text is Surge's)"""
    p = {"key": key, "name": name, "min": lo, "max": hi, "default": lo, "display": "int", "dynamic_display": True,
         "bind": ["intr", pattern]}
    p.update(kw)
    return p


def eng_opts(key, name, options, default=0, **kw):
    p = {"key": key, "name": name, "options": options, "default": default, "bind": ["engine"]}
    p.update(kw)
    return p


# reset=False: a double tap on the control keeps MPC's value overlay instead of setting it back to its default (vst.json
# "double_tap"): for a position in a list (a wavetable, a patch, a routing), where a default means nothing
def eng_num(key, name, lo, hi, default, **kw):
    p = {"key": key, "name": name, "min": lo, "max": hi, "default": default, "dynamic_display": True,
         "bind": ["engine"]}
    p.update(kw)
    return p


def trigger(key, name):
    return {"key": key, "name": name, "min": 0.0, "max": 1.0, "momentary": True, "type": "trigger", "default": 0.0,
            "bind": ["engine"]}


# Pick mode's buttons and lists are steps of MPC's UNDO history (src/engine.cpp, undoableSet). UNDO sets a parameter back
# to what MPC read before the tap, and sends nothing if that is what it reads now (a Force, 2026-12-02), so after a tap
# the engine reports each at the other of two rests (UNDO_REST): a trigger 0 or 0.25, a list or mod_pick option 0 or
# its last ("Rest", no cell or plate). These triggers are the engine's to report (not momentary: the wrapper would put
# them back to 0).
UNDO_REST = 0.25


def pick_trigger(key, name):
    p = trigger(key, name)
    p["momentary"] = False
    return p


def readout(key, name):
    return {"key": key, "name": name, "min": 0.0, "max": 1.0, "default": 0.0, "display": "string", "type": "readout",
            "bind": ["engine"]}


P = []
# ---- 0.1.0 -----------------------------------------------------------------------------------------------------------
# what the pages show
P += [
    opt("scene", "Edit Scene", "scene_active", ["A", "B"]),
    eng_opts("osc_sel", "Oscillator", ["1", "2", "3"]),
    eng_opts("lfo_sel", "LFO", LFO_NAMES),
    eng_opts("fx_sel", "FX Slot", FX_SLOT_NAMES),
]
# STEP SEQ (the selected LFO's step sequencer)
P += [eng_num("seq_%d" % (i + 1), "Step %d" % (i + 1), -1.0, 1.0, 0.0) for i in range(16)]
P += [eng_num("seq_start", "Loop Start", 1, 16, 1, display="int"), eng_num("seq_end", "Loop End", 1, 16, 16,
                                                                            display="int")]
# OSC
P += [opt("osc_type", "Osc Type", "%s_osc%o_type")]
P += [cont("osc_p%d" % (i + 1), "Osc Param %d" % (i + 1), "%%s_osc%%o_param%d" % i) for i in range(7)]
P += [
    opt("osc_octave", "Osc Octave", "%s_osc%o_octave", ["-3", "-2", "-1", "0", "+1", "+2", "+3"]),
    cont("osc_pitch", "Osc Pitch", "%s_osc%o_pitch"),
    onoff("osc_keytrack", "Osc Keytrack", "%s_osc%o_keytrack"),
    onoff("osc_retrig", "Osc Retrigger", "%s_osc%o_retrigger"),
    eng_num("wt", "Wavetable", 0, len(wt_pictures()) - 1, 0, display="int", nudge_pct=10, poll=False, reset=False),
    trigger("wt_prev", "Wavetable Prev"), trigger("wt_next", "Wavetable Next"),
    trigger("wt_cat_prev", "WT Folder Prev"), trigger("wt_cat_next", "WT Folder Next"),
    trigger("wt_rescan", "WT Rescan"),
    readout("wt_name", "Wavetable Name"), readout("wt_folder", "Wavetable Folder"),
    eng_num("wt_pic", "Wavetable Picture", 0, len(wt_pictures()), 0, display="int", poll=False),
]
# MIXER
P += [cont("mix_%s" % k, "%s Level" % n, "%%s_level_%s" % MIX_SURGE[k]) for k, n in MIX_CHANNELS]
P += [cont("mix_pfg", "Pre-Filter Gain", "%s_level_pfg")]
P += [onoff("mute_%s" % k, "%s Mute" % n, "%%s_mute_%s" % MIX_SURGE[k]) for k, n in MIX_CHANNELS]
P += [onoff("solo_%s" % k, "%s Solo" % n, "%%s_solo_%s" % MIX_SURGE[k]) for k, n in MIX_CHANNELS]
P += [opt("route_%s" % k, "%s Route" % n, "%%s_route_%s" % MIX_SURGE[k], ["F1", "BOTH", "F2"]) for k, n in MIX_CHANNELS]
P += [
    opt("fm_routing", "FM Routing", "%s_fm_switch"),
    cont("fm_depth", "FM Depth", "%s_fm_depth"),
    cont("noise_color", "Noise Color", "%s_noisecol"),
    cont("osc_drift", "Osc Drift", "%s_drift"),
    cont("sc_volume", "Scene Volume", "%s_volume"),
    cont("sc_pan", "Scene Pan", "%s_pan"),
    cont("sc_width", "Scene Width", "%s_pan2"),
]
# FILTER
P += [opt("fb_config", "Filter Config", "%s_fb_config")]
for n in (1, 2):
    P += [
        opt("f%d_type" % n, "Filter %d Type" % n, "%%s_filter%d_type" % n),
        intrange("f%d_subtype" % n, "Filter %d Subtype" % n, "%%s_filter%d_subtype" % n, 0, 7),
        cont("f%d_cutoff" % n, "Filter %d Cutoff" % n, "%%s_filter%d_cutoff" % n),
        cont("f%d_res" % n, "Filter %d Resonance" % n, "%%s_filter%d_resonance" % n),
        cont("f%d_env" % n, "Filter %d FEG Amount" % n, "%%s_filter%d_envmod" % n),
        cont("f%d_ktrk" % n, "Filter %d Keytrack" % n, "%%s_filter%d_keytrack" % n),
    ]
P += [
    onoff("f2_offset", "Filter 2 Offset Mode", "%s_f2_cf_is_offset"),
    onoff("f2_linkres", "Link Resonance", "%s_f2_link_resonance"),
    cont("feedback", "Feedback", "%s_feedback"),
    cont("f_balance", "Filter Balance", "%s_f_balance"),
    cont("highpass", "Highpass", "%s_lowcut"),
    opt("ws_type", "Waveshaper Type", "%s_ws_type"),
    cont("ws_drive", "Waveshaper Drive", "%s_ws_drive"),
]
# ENVELOPES (Surge: env1 = Amp EG, env2 = Filter EG)
for pre, n, nm in (("aeg", 1, "Amp EG"), ("feg", 2, "Filter EG")):
    P += [
        cont("%s_a" % pre, "%s Attack" % nm, "%%s_env%d_attack" % n),
        cont("%s_d" % pre, "%s Decay" % nm, "%%s_env%d_decay" % n),
        cont("%s_s" % pre, "%s Sustain" % nm, "%%s_env%d_sustain" % n),
        cont("%s_r" % pre, "%s Release" % nm, "%%s_env%d_release" % n),
        opt("%s_ash" % pre, "%s Attack Shape" % nm, "%%s_env%d_attack_shape" % n),
        opt("%s_dsh" % pre, "%s Decay Shape" % nm, "%%s_env%d_decay_shape" % n),
        opt("%s_rsh" % pre, "%s Release Shape" % nm, "%%s_env%d_release_shape" % n),
        opt("%s_mode" % pre, "%s Mode" % nm, "%%s_env%d_mode" % n),
    ]
# LFO (the selected one)
P += [
    opt("lfo_shape", "LFO Shape", "%s_lfo%l_shape", ["Sine", "Triangle", "Square", "Sawtooth", "Noise", "S&H",
                                                     "Envelope", "Step Seq", "MSEG", "Formula"]),
    cont("lfo_rate", "LFO Rate", "%s_lfo%l_rate"),
    cont("lfo_phase", "LFO Phase", "%s_lfo%l_phase"),
    cont("lfo_amp", "LFO Amplitude", "%s_lfo%l_magnitude"),
    cont("lfo_deform", "LFO Deform", "%s_lfo%l_deform"),
    opt("lfo_trig", "LFO Trigger", "%s_lfo%l_trigmode"),
    onoff("lfo_uni", "LFO Unipolar", "%s_lfo%l_unipolar"),
    cont("lfo_delay", "LFO EG Delay", "%s_lfo%l_delay"),
    cont("lfo_attack", "LFO EG Attack", "%s_lfo%l_attack"),
    cont("lfo_hold", "LFO EG Hold", "%s_lfo%l_hold"),
    cont("lfo_decay", "LFO EG Decay", "%s_lfo%l_decay"),
    cont("lfo_sustain", "LFO EG Sustain", "%s_lfo%l_sustain"),
    cont("lfo_release", "LFO EG Release", "%s_lfo%l_release"),
]
# MOD (the edited scene's modulation routings, and the global ones)
P += [
    eng_num("mod_slot", "Mod Slot", 1, 64, 1, display="int", reset=False),
    eng_opts("mod_src", "Mod Source", MOD_SOURCES, 0),
    eng_num("mod_depth", "Mod Depth", -1.0, 1.0, 0.0),
    trigger("mod_learn", "Mod Learn"), pick_trigger("mod_clear", "Mod Clear"),
    readout("mod_target", "Mod Target"), readout("mod_info", "Mod Info"),
]
# FX (the selected slot)
P += [
    {"key": "fx_type", "name": "FX Type", "options": [n for _, n in FX_TYPES], "default": 0,
     "bind": ["int", "fx%x_type", [i for i, _ in FX_TYPES]]},
]
P += [cont("fx_p%d" % (i + 1), "FX Param %d" % (i + 1), "fx%%x_p%d" % i) for i in range(12)]
P += [eng_opts("fx_on", "FX On", ["Off", "On"], 1)]
P += [cont("send_%d" % (i + 1), "Send %d" % (i + 1), "%%s_send_fx_%d" % (i + 1)) for i in range(4)]
P += [cont("ret_%d" % (i + 1), "Return %d" % (i + 1), "volume_FX%d" % (i + 1)) for i in range(4)]
P += [opt("fx_bypass", "FX Chain", "fx_bypass", ["All FX", "No Send", "No Send/Glb", "All Off"])]
# PATCH / VOICE
P += [
    eng_num("patch", "Patch", 0, factory_patches() - 1, 0, display="int", nudge_pct=10, poll=False, reset=False),
    trigger("patch_prev", "Patch Prev"), trigger("patch_next", "Patch Next"),
    trigger("cat_prev", "Category Prev"), trigger("cat_next", "Category Next"),
    trigger("patch_load", "Load Patch"), trigger("patch_save", "Save Patch"),
    readout("patch_name", "Loaded Patch"), readout("patch_browse", "Browse"), readout("patch_cat", "Category"),
    opt("play_mode", "Play Mode", "%s_polymode", PLAY_MODES),
    intrange("poly_limit", "Poly Limit", "polylimit", 2, 32, default=16, qlink_ticks=1),
    cont("portamento", "Portamento", "%s_portamento"),
    intrange("bend_up", "Bend Up", "%s_pbrange_up", 0, 24, default=2),
    intrange("bend_dn", "Bend Down", "%s_pbrange_dn", 0, 24, default=2),
    opt("scene_mode", "Scene Mode", "scenemode"),
    intrange("split_key", "Split Point", "splitkey", 0, 127, default=60),
    cont("volume", "Volume", "volume"),
    trigger("panic", "Panic"),
]
# MACROS (Surge's 8 macro controls, with the patch's own names)
P += [eng_num("macro_%d" % (i + 1), "Macro %d" % (i + 1), 0.0, 1.0, 0.0) for i in range(8)]
P += [readout("macro_%d_name" % (i + 1), "Macro %d Name" % (i + 1)) for i in range(8)]
# ---- 0.3.0 -----------------------------------------------------------------------------------------------------------
# The OSC page's live waveform: one cycle of the selected oscillator as WAVE_COLS columns. Each column is the highest
# (wf_N) and the lowest (wb_N) level the cycle reaches inside it, 0..WAVE_LEVELS-1 (the middle one is zero), which the
# engine sets and reports itself (mpc_engine_changed); panel_art draws a filmstrip for each of the two that every
# column shows, stacked. Display only: the engine ignores a host write.
WAVE_COLS, WAVE_LEVELS = 128, 109   # 109 levels of 1 px: a 109 px tall strip of 109 frames (11881 px)
P += [eng_num("wf_%d" % (i + 1), "Wave Top %d" % (i + 1), 0, WAVE_LEVELS - 1, (WAVE_LEVELS - 1) // 2, display="int",
              poll=False) for i in range(WAVE_COLS)]
P += [eng_num("wb_%d" % (i + 1), "Wave Bottom %d" % (i + 1), 0, WAVE_LEVELS - 1, (WAVE_LEVELS - 1) // 2,
              display="int", poll=False) for i in range(WAVE_COLS)]
# a tap on the waveform steps its speed (OFF and the sweep's paces); the line under it shows the speed and the plugin's
# own timing (its peak share of an audio block, late blocks), counted from the tap
P += [trigger("wave_tap", "Wave Speed"), readout("wave_info", "Wave Info")]
# Value pop-overs: MPC cuts a value text too wide for its box ("Inharmo..."), so after the host sets one of these to a
# value MPC would cut, the whole text pops up over the value row for a second (src/engine.cpp, Value pop-overs). Which
# one is up (0: none, n: POP_KEYS[n - 1]): the engine sets and reports it itself (mpc_engine_changed); the skin shows
# pop-over n while it is at n (IndexedEnabling). Display only: a host write is ignored. POP_KEYS: every control whose
# value text is Surge's own words (the survey of all pages, 2026-11-29: OSC, FILTER and FX; the others' numbers fit).
POP_KEYS = (["osc_p%d" % (i + 1) for i in range(7)] + ["f1_subtype", "f2_subtype"] +
            ["fx_p%d" % (i + 1) for i in range(12)])
P += [eng_opts("value_pop", "Value Pop-over", ["Off"] + POP_KEYS)]
# Modulation from any page (src/engine.cpp, Pick mode): the MOD triangle in a page's corner opens the source list
# (mod_pick_src, a popup); picking a source turns pick mode on (mod_mode, which the engine sets and reports: it shows the
# prompt bar and a tap plate over every control that can be a target). The engine puts mod_pick_src back to its option 0
# (no source, no cell for it in the list) right after a pick, so no cell stays lit and a tap on any cell, the same source
# again too, is a change MPC sends. A tap on a plate sets mod_pick to that control's number (MOD_TARGETS[n - 1]): the
# routing from the source to it is made (or, made already, selected), and the bar's DEPTH (mod_depth) and CLEAR
# (mod_clear) act on it; the engine puts mod_pick back to 0 a moment later (the plate's lit image is the flash). CL.ALL
# (mod_clear_all) asks (mod_ask): THIS PAGE (mod_clear_here) removes the source's routings to what the page shows, ALL
# PAGES (mod_clear_every) all of them, CANCEL (mod_ask_cancel) neither. DONE (mod_done) ends pick mode. mod_sel: a routing
# is selected (DEPTH and CLEAR shown, else dimmed); mod_has: the source has a routing (CLEAR ALL shown, else dimmed).
# mm_<key>: what each target's mark shows (None; Mod: some routing targets it; Source: the picked source does; Can't:
# the picked source can't modulate it; Selected: the routing DEPTH and CLEAR act on). msrc_<n>: the mark on source n's
# cell in the open list (Off while no list is open; Other: it has routings, none on this page; Here: one on this page
# at least; the same three with "Pick": it is pick mode's source). All these the engine sets and reports; they are
# display only: a host write that isn't a tap is ignored.
MOD_TARGETS = [p["key"] for p in P if p["bind"][0] == "cont"]
# the source list's names: Surge's, short enough for its cells; its group headings in panel.py (MOD_LIST_GROUPS)
MOD_PICK_NAMES = (["Velocity", "Keytrack", "Poly AT", "Channel AT", "Pitch Bend", "Mod Wheel"] +
                  ["Macro %d" % (i + 1) for i in range(8)] + ["Amp EG", "Filter EG"] +
                  ["LFO %d" % (i + 1) for i in range(6)] + ["S-LFO %d" % (i + 1) for i in range(6)] +
                  ["Timbre", "Rel. Velocity", "Random Bi", "Random Uni", "Altern. Bi", "Altern. Uni", "Breath",
                   "Expression", "Sustain", "Lowest Key", "Highest Key", "Latest Key"])
assert len(MOD_PICK_NAMES) == len(MOD_SOURCES)
MARK_STATES = ["None", "Mod", "Source", "Can't", "Selected"]
SRC_MARK_STATES = ["Off", "Other", "Here", "Pick", "Pick Other", "Pick Here"]
P += [eng_opts("mod_pick_src", "Mod Pick Source", ["-"] + MOD_PICK_NAMES + ["Rest"], 0),
      eng_opts("mod_mode", "Mod Pick Mode", ["Off", "On"]),
      eng_opts("mod_pick", "Mod Pick Target", ["None"] + MOD_TARGETS + ["Rest"]),
      pick_trigger("mod_done", "Mod Pick Done"),
      readout("mod_bar", "Mod Pick Prompt")]
P += [eng_opts("mm_%s" % k, "Mod Mark %s" % next(p["name"] for p in P if p["key"] == k), MARK_STATES)
      for k in MOD_TARGETS]
P += [eng_opts("mod_sel", "Mod Pick Selected", ["Off", "On"]),
      eng_opts("mod_has", "Mod Pick Has Routings", ["Off", "On"]),
      pick_trigger("mod_clear_all", "Mod Pick Clear All")]
P += [eng_opts("msrc_%d" % (i + 1), "Mod Source Mark %s" % n, SRC_MARK_STATES) for i, n in enumerate(MOD_PICK_NAMES)]
P += [eng_opts("mod_ask", "Mod Pick Clear Ask", ["Off", "On"]),
      pick_trigger("mod_clear_here", "Mod Pick Clear Page"), pick_trigger("mod_clear_every", "Mod Pick Clear Every"),
      pick_trigger("mod_ask_cancel", "Mod Pick Clear Cancel")]
# the page each target is on (panel.py checks it against the layout): the source list's "Here" marks
MOD_PAGE_PREFIX = [("osc_p", 0), ("mix_", 1), ("fm_", 1), ("noise_", 1), ("osc_drift", 1), ("sc_", 1), ("f1_", 2),
                   ("f2_", 2), ("feedback", 2), ("f_balance", 2), ("highpass", 2), ("ws_", 2), ("aeg_", 3), ("feg_", 3),
                   ("lfo_", 3), ("send_", 6), ("ret_", 6), ("fx_", 6), ("portamento", 7), ("volume", 7)]
MOD_TARGET_PAGE = [next(t for pre, t in MOD_PAGE_PREFIX if k.startswith(pre)) for k in MOD_TARGETS]
# Every page with a target has the MOD triangle (panel.mod_corner) and its own source list: mod_pick_src on page 0 (OSC,
# the first), mod_pick_src_<t> on page t (appended later), so the engine knows the page a source was picked on. The
# page names (panel.py TABS, which checks them) go into CL.ALL's question.
MOD_PAGES = sorted(set(MOD_TARGET_PAGE))
MOD_PAGE_NAMES = ["OSC", "MIXER", "FILTER", "ENV/LFO", "STEP SEQ", "MOD", "FX", "PATCH"]


def mod_list_key(t):
    """page t's source list parameter"""
    return "mod_pick_src" if t == 0 else "mod_pick_src_%d" % t


P += [eng_opts(mod_list_key(t), "Mod Pick Source %s" % MOD_PAGE_NAMES[t].title(), ["-"] + MOD_PICK_NAMES + ["Rest"], 0)
      for t in MOD_PAGES if t]
# The MOD page as a list of the edited scene's routings (src/engine.cpp, The MOD list), as the desktop Surge XT's
# modulation list: ML_ROWS rows at a time, sorted by target in the pages' order (src/engine.cpp mlSlots), then source.
# Per row r: ml_row_r (the row has a routing: its controls shown), ml_num_r (its number in the list), ml_src_r (its
# source: a popup of MOD_PICK_NAMES whose field shows the source; a pick re-routes it from that source, keeping target
# and depth; the value rests as a pick mode list's does, so each pick is a step of MPC's UNDO), ml_tgt_r (the target's
# name), ml_depth_r (depth and polarity, -1..1: a horizontal slider). ml_sel: the selected row (a tap on a target, or
# a touch of a row's controls), which CLEAR removes. ml_up / ml_down: a page of rows up / down; ml_pos what the rows
# show ("1-7 / 12"). NEW (mod_pick_src_5) is the MOD page's own source list: a pick starts
# pick mode, as from a page's MOD triangle, and its target is tapped on another page. CLEAR ALL (ml_clear_all) asks
# (ml_ask, the question in ml_info): YES (ml_yes) removes every routing in the list, CANCEL (ml_no) none. ml_info: what
# was done, or pick mode's prompt. The engine sets and reports all but the taps; a host write of the rest is ignored.
ML_ROWS = 7
MOD_LIST_PAGES = MOD_PAGES + [5]
P += [eng_opts(mod_list_key(5), "Mod New Source", ["-"] + MOD_PICK_NAMES + ["Rest"], 0)]
MOD_LIST_KEYS = [mod_list_key(t) for t in MOD_LIST_PAGES]
for r in range(1, ML_ROWS + 1):
    P += [eng_opts("ml_row_%d" % r, "Mod List Row %d" % r, ["Off", "On"]),
          readout("ml_num_%d" % r, "Mod List Number %d" % r),
          eng_opts("ml_src_%d" % r, "Mod List Source %d" % r, ["-"] + MOD_PICK_NAMES + ["Rest"], 0,
                   dynamic_display=True),
          readout("ml_tgt_%d" % r, "Mod List Target %d" % r),
          eng_num("ml_depth_%d" % r, "Mod List Depth %d" % r, -1.0, 1.0, 0.0)]
P += [eng_opts("ml_sel", "Mod List Selected", [str(r) for r in range(1, ML_ROWS + 1)]),
      trigger("ml_up", "Mod List Up"), trigger("ml_down", "Mod List Down"),
      readout("ml_pos", "Mod List Position"), readout("ml_info", "Mod List Info"),
      pick_trigger("ml_clear", "Mod List Clear"), pick_trigger("ml_clear_all", "Mod List Clear All"),
      eng_opts("ml_ask", "Mod List Clear Ask", ["Off", "On"]),
      pick_trigger("ml_yes", "Mod List Clear Yes"), pick_trigger("ml_no", "Mod List Clear Cancel")]
ML_SRC_KEYS = ["ml_src_%d" % r for r in range(1, ML_ROWS + 1)]
# the popups drawn as the MOD source list (panel_art: MOD_LIST's grid, its group headings, option 0 and Rest no cell)
GRID_LIST_KEYS = MOD_LIST_KEYS + ML_SRC_KEYS
# The VOICE / PATCH pop-over (src/engine.cpp, The pop-over), over every page from the triangle in its top left corner
# (vp_open, a tap opens or closes it; CLOSE: vp_close). Its sub-pages (vp_page, the tabs in its header): BROWSE, the
# patch browser, and VOICE, the scenes and play mode. vp_view (Closed, the sub-page shown, or Keys: the on-screen
# keyboard over BROWSE), vp_shown (open at all) and vp_back (REVERT can take the sound back) the engine sets and
# reports; the skin shows the pop-over's parts by them.
# The browser: three lists side by side, PB_ROWS rows each: SOURCE (All, Factory, User, the third-party authors), TYPE
# (All and the types the source has: the patch folders' names) and the patches of that source and type (and of the
# search text). Per list x in s, t, p: pb<x>_<r> the row's text, pb<x>_sel the row lit as selected (None: none shown;
# the engine's to report), pb<x>_up / pb<x>_dn a page of rows up / down. pb_pos: how many patches the list has.
PB_ROWS = 7
PB_LISTS = ("s", "t", "p")
VP_VIEWS = ["Closed", "Browse", "Voice", "Keys"]
P += [trigger("vp_open", "Voice Patch Pop-over"), trigger("vp_close", "Voice Patch Close"),
      eng_opts("vp_page", "Voice Patch Sub-page", VP_VIEWS[1:3]),
      eng_opts("vp_view", "Voice Patch View", VP_VIEWS),
      eng_opts("vp_shown", "Voice Patch Shown", ["Off", "On"]),
      eng_opts("vp_back", "Voice Patch Can Revert", ["Off", "On"]),
      trigger("vp_revert", "Patch Revert")]
for x, name in zip(PB_LISTS, ("Source", "Type", "Patch")):
    P += [readout("pb%s_%d" % (x, r), "Browser %s %d" % (name, r)) for r in range(1, PB_ROWS + 1)]
    P += [eng_opts("pb%s_sel" % x, "Browser %s Row" % name, ["None"] + [str(r) for r in range(1, PB_ROWS + 1)]),
          trigger("pb%s_up" % x, "Browser %s Up" % name), trigger("pb%s_dn" % x, "Browser %s Down" % name)]
P += [readout("pb_pos", "Browser Position")]
# The rows and the columns' titles are touch pads (panel_art: a film knob with nothing to see, over the row's text):
# a pad's touch (Mouse Down) sets its trigger, pb<x>_tap_<r> (a row: it selects that row) or pb<x>_head (a title: the
# column takes the data wheel, nothing changes), and gives MPC's focus to the pad, whose value is pb_nav, the same for
# every pad. pb_nav's moves are the data wheel (one selection step a click, in the column that has it, pb_focus, framed)
# or, close after a touch, the finger dragging (the rows scroll with it, and the touch's selection is taken back).
# A push of the wheel on a pad (pb_push): SOURCE and TYPE hand the wheel to the next column, PATCHES loads the selected
# patch at once. pb<x>_bar: each column's scroll bar (a slider: its thumb where the rows shown are, the arrows at its
# ends when there are more rows above or below; dragged, it scrolls).
PB_FOCUS = ["None", "Source", "Type", "Patches"]
PB_BAR_FRAMES = 32         # a scroll bar's filmstrips: frame 0 nothing (the rows fit), then 31 edge positions
P += [eng_num("pb_nav", "Browser Wheel", 0.0, 1.0, 0.5, reset=False), trigger("pb_push", "Browser Push"),
      eng_opts("pb_focus", "Browser Focus", PB_FOCUS)]
for x, name in zip(PB_LISTS, ("Source", "Type", "Patch")):
    P += [trigger("pb%s_tap_%d" % (x, r), "Browser %s Tap %d" % (name, r)) for r in range(1, PB_ROWS + 1)]
    P += [trigger("pb%s_head" % x, "Browser %s Title" % name),
          eng_num("pb%s_bar" % x, "Browser %s Scroll" % name, 0.0, 1.0, 0.0, reset=False)]
# The patch list grouped by source (OPTIONS: pb_group; with SOURCE All and a TYPE or a search): each source's patches
# under a title row, in a box. pbp_kind_<r>: what row r is (Plain: no box; Title: a source's, pbp_head_<r> its text;
# Member: a patch in a box; Last: the box's last). pbp_info_<r>: the row's source and type, where the lists don't say
# them (OPTIONS: pb_info), right of the name: four factory and third-party patches are all called "Clarinet".
PB_KINDS = ["Plain", "Title", "Member", "Last"]
for r in range(1, PB_ROWS + 1):
    P += [eng_opts("pbp_kind_%d" % r, "Browser Row %d Kind" % r, PB_KINDS),
          readout("pbp_head_%d" % r, "Browser Group %d" % r), readout("pbp_info_%d" % r, "Browser Patch Info %d" % r)]
# The search: the field over the patch list (pb_find_open: a tap opens the keyboard), its text (pb_find), what it shows
# (pb_find_state: Hidden while BROWSE isn't shown, Empty: the "SEARCH" placeholder, Text: the text and the X,
# pb_find_clear). OPTIONS (pb_opts_tap) shows the options panel (pb_opts) with pb_group and pb_info, kept in the user
# folder's browser.conf.
P += [readout("pb_find", "Browser Search"), eng_opts("pb_find_state", "Browser Search Shown", ["Hidden", "Empty", "Text"]),
      trigger("pb_find_open", "Browser Search Edit"), trigger("pb_find_clear", "Browser Search Clear"),
      trigger("pb_opts_tap", "Browser Options"), eng_opts("pb_opts", "Browser Options Shown", ["Off", "On"]),
      eng_opts("pb_group", "Browser Group by Source", ["Off", "On"], 1),
      eng_opts("pb_info", "Browser Source and Type", ["Off", "On"], 1)]
# The on-screen keyboard (vp_view Keys, for the search now; SAVE AS and the patch's name and notes later): its keys a
# radio group (kb_key, option 0 none: the engine reports it back there after each key), the text (kb_text, with the
# cursor at its end), a line about it (kb_info: the patches it finds), SHIFT's state (kb_shift: Hidden while no keyboard
# is shown, Off, Shift: the next letter a capital, Caps: every letter). KB_ROWS: the keys, row by row, with their
# widths in key units (11 a row).
KB_ROWS = [[("1", 1), ("2", 1), ("3", 1), ("4", 1), ("5", 1), ("6", 1), ("7", 1), ("8", 1), ("9", 1), ("0", 1),
            ("DEL", 1)],
           [("Q", 1), ("W", 1), ("E", 1), ("R", 1), ("T", 1), ("Y", 1), ("U", 1), ("I", 1), ("O", 1), ("P", 1),
            ("-", 1)],
           [("A", 1), ("S", 1), ("D", 1), ("F", 1), ("G", 1), ("H", 1), ("J", 1), ("K", 1), ("L", 1), ("'", 1),
            ("&", 1)],
           [("SHIFT", 1), ("Z", 1), ("X", 1), ("C", 1), ("V", 1), ("B", 1), ("N", 1), ("M", 1), (",", 1), (".", 1),
            ("_", 1)],
           [("CLEAR", 2), ("SPACE", 7), ("DONE", 2)]]
KB_KEYS = [k for row in KB_ROWS for k, _ in row]
assert len(KB_KEYS) == len(set(KB_KEYS)) and all(sum(w for _, w in row) == 11 for row in KB_ROWS)
P += [eng_opts("kb_key", "Keyboard Key", ["None"] + KB_KEYS), readout("kb_text", "Keyboard Text"),
      readout("kb_info", "Keyboard Info"), eng_opts("kb_shift", "Keyboard Shift", ["Hidden", "Off", "Shift", "Caps"])]
# The scroll bars' thumbs are as long as the share of the list shown: pb<x>_bar's filmstrip draws the thumb from its top
# down to the bar's end, pb<x>_bar_end's (over it, display only) the track again from the thumb's bottom down
P += [eng_num("pb%s_bar_end" % x, "Browser %s Scroll End" % name, 0.0, 1.0, 0.0, reset=False)
      for x, name in zip(PB_LISTS, ("Source", "Type", "Patch"))]

# ---- checks --------------------------------------------------------------------------------------------------------
keys = [p["key"] for p in P]
assert len(keys) == len(set(keys)), "duplicate key"
for p in P:
    assert "__" not in p["key"]

# ---- write ---------------------------------------------------------------------------------------------------------
KIND = {"cont": "B_CONT", "int": "B_INT", "bool": "B_BOOL", "intr": "B_INTR", "engine": "B_ENGINE"}


class Out(io.StringIO):
    """a generated file, written only when its text changed: an unchanged source keeps its time, so ninja doesn't
    recompile the engine (and relink Surge) on every build"""

    def __init__(self, path):
        super().__init__()
        self.path = path

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        if exc[0] is None:
            text = self.getvalue()
            if not os.path.exists(self.path) or open(self.path).read() != text:
                with open(self.path, "w") as f:
                    f.write(text)


def main():
    out = [dict((k, v) for k, v in p.items() if k != "bind") for p in P]
    json.dump({"name": "SurgeXXL", "params": out}, open(os.path.join(ROOT, "params.json"), "w"), indent=1)
    with Out(os.path.join(ROOT, "src", "param_ids.h")) as f:
        f.write("// GENERATED by tools/gen_params.py -- do not edit. VST parameter indices (append-only).\n#pragma once\n")
        for i, k in enumerate(keys):
            f.write("#define P_%s %d\n" % (k.upper(), i))
        f.write("#define P_COUNT %d\n" % len(keys))
        f.write("// the modulation targets (MOD_TARGETS, mod_pick's options 1..): their marks mm_<key> are in the same order\n")
        f.write("#define MOD_TARGET_COUNT %d\n#define P_MM_FIRST P_MM_%s\n" % (len(MOD_TARGETS), MOD_TARGETS[0].upper()))
        f.write("// the page (panel.py TABS) each target is on, and the source list's marks msrc_<n> (mod_pick_src's options 1..)\n")
        f.write("#define MOD_TARGET_PAGES {%s}\n" % ", ".join(str(t) for t in MOD_TARGET_PAGE))
        f.write("#define MOD_SOURCE_COUNT %d\n#define P_MSRC_FIRST P_MSRC_1\n" % len(MOD_PICK_NAMES))
        f.write("// the MOD list's rows on the page\n#define ML_ROWS %d\n" % ML_ROWS)
        f.write("// pick mode's second rest (UNDO_REST): a trigger's; a list's and mod_pick's is their last option, \"Rest\"\n")
        f.write("#define UNDO_REST %gf\n" % UNDO_REST)
        f.write("// the pop-over's browser: rows per list\n#define PB_ROWS %d\n" % PB_ROWS)
        f.write("// the browser's scroll bars: frames (0: none; then the thumb's top from the bottom up, its end from the top down)\n"
                "#define PB_BAR_FRAMES %d\n" % PB_BAR_FRAMES)
        f.write("// the on-screen keyboard's keys (kb_key's options 1..)\n#define KB_KEYS {%s}\n#define KB_KEY_COUNT %d\n" %
                (", ".join('"%s"' % k.replace("\\", "\\\\").replace('"', '\\"') for k in KB_KEYS), len(KB_KEYS)))
        f.write("// the sources' short names (the list's), for the bar's prompt\n#define MOD_SOURCE_NAMES {%s}\n" %
                ", ".join('"%s"' % n for n in MOD_PICK_NAMES))
        f.write("// per page (panel.py TABS): its source list parameter (-1: none; MOD's is NEW) and its name\n")
        f.write("#define MOD_PAGE_COUNT %d\n#define MOD_LIST_PARAMS {%s}\n#define MOD_PAGE_NAMES {%s}\n" % (
            len(MOD_PAGE_NAMES), ", ".join("P_%s" % mod_list_key(t).upper() if t in MOD_LIST_PAGES else "-1"
                                           for t in range(len(MOD_PAGE_NAMES))),
            ", ".join('"%s"' % n for n in MOD_PAGE_NAMES)))
    with Out(os.path.join(ROOT, "src", "param_table.inc")) as f:
        f.write("// GENERATED by tools/gen_params.py -- do not edit. {key, binding, Surge storage-name pattern, option\n"
                "// count, the Surge value of each option (B_INT), min, max (VST units)}\n")
        for p in P:
            b = p["bind"]
            pat = b[1] if len(b) > 1 else ""
            vals = b[2] if b[0] == "int" else []
            nopt = len(p.get("options", []))
            lo, hi = (0.0, float(max(nopt - 1, 1))) if p.get("options") else (float(p["min"]), float(p["max"]))
            f.write('{"%s", %s, "%s", %d, {%s}, %sf, %sf},\n' % (p["key"], KIND[b[0]], pat, len(vals),
                                                                ", ".join(str(v) for v in vals), repr(lo), repr(hi)))
    with Out(os.path.join(ROOT, "src", "wt_pictures.inc")) as f:
        f.write("// GENERATED by tools/gen_params.py -- do not edit. Factory and third-party wavetables with a picture\n"
                "// (index + 1 = the wt_pic value that shows it; tools/wt_art.py draws them).\n")
        for rel in wt_pictures():
            f.write('"%s",\n' % rel.replace("\\", "\\\\").replace('"', '\\"'))
    print("gen_params: %d parameters, %d wavetable pictures" % (len(P), len(wt_pictures())))


if __name__ == "__main__":
    main()
