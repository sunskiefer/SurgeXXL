#!/usr/bin/env python3
"""SurgeXXL's pages: where every control sits on MPC's plugin screen (1280 x 628).

    python3 tools/panel.py --write     (writes layout.conf from this file and qlinks.json)
    python3 tools/panel.py --check     (fails when layout.conf is stale)

The look (0.3.0): a black metal panel with raised Roboto letters, knobs with a black centre that turn inside a groove
of amber light, dark amber LCD screens with Roboto text, keys whose letters light. tools/plates.py renders the panel,
the keys and the knobs' 128 positions in Blender (art/plates/); tools/panel_art.py puts them together as the skin.
layout.conf only carries the tabs, one framework widget per control and the Q-Links. Coordinates are page pixels
(x 0..1280, y 0..628); layout.conf's are Force Shadow pixels (y + 86).

MPC shows eight tabs (TABS); a tab holds one or more pages (PAGES), reached by pressing the tab again, as its Q-Link
banks are. Q-Links come from qlinks.json (format "qlink-map 1"): per page, knob n = Q-Link bank (n-1)//8 + 1, knob
(n-1)%8 + 1. A page missing from it gets the default order (DEFAULT_QLINKS).
"""
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
Y0 = 86
W, H = 1280, 628
QLINK_FILE = os.path.join(ROOT, "qlinks.json")

# (id, MPC tab, name)
PAGES = [("osc", "OSC", "OSC"), ("mixer", "MIXER", "MIXER"), ("scene", "MIXER", "SCENE"), ("filter", "FILTER", "FILTER"),
         ("env", "ENV / LFO", "ENV"), ("lfo", "ENV / LFO", "LFO"), ("stepseq", "STEP SEQ", "STEP SEQ"), ("mod", "MOD", "MOD"),
         ("fx", "FX", "FX"), ("fxslots", "FX", "FX SLOTS"), ("patch", "PATCH", "PATCHES"), ("macros", "PATCH", "MACROS"),
         ("voice", "PATCH", "VOICE")]
PAGE_IDS = [p[0] for p in PAGES]
TABS = [p[2] for p in PAGES]
MPC_TABS = list(dict.fromkeys(p[1] for p in PAGES))

PARAMS = json.load(open(os.path.join(ROOT, "params.json")))["params"]
P = {p["key"]: p for p in PARAMS}
FACTS = json.load(open(os.path.join(ROOT, "tools", "surge_facts.json")))


def options(key):
    return P[key]["options"]


# ---------------------------------------------------------------------------------------------------- control helpers
# Every control: {"tab", "kind", "key", ...geometry...}. Kinds:
#   knob    a knob of a set size (KNOB): cx, cy, size, name (raised letters; or labels_by: per-type names), its value in
#           a small LCD under it; bi=True lights from the middle, options=True: it stands on its options
#   seg     option keys: rects [(x, y, w, h)] one per option, texts
#   key     a trigger, or an Off/On option: x, y, w, h, text
#   popup   an LCD that opens the option list
#   touch   an LCD with a live value: tap it, then turn the data wheel (or its Q-Link)
#   readout live text on an LCD: x, y, w, h, size, align
#   row     a row of the patch browser
#   picture the wavetable's picture
KNOB = {"L": (50, 126), "M": (40, 104)}       # radius, strip cell (cell x 128 frames stays under MPC's 16384 px)
NAME_FS, VALUE_FS, KEY_FS = 34, 31, 28
C = []
ART = {t: [] for t in range(len(TABS))}       # ("sec", x, y, w, h) ("lcd"/"win", x, y, w, h) ("text", x, y, w, h, s, fs, align)


def add(tab, kind, key, **kw):
    d = {"tab": tab, "kind": kind, "key": key}
    d.update(kw)
    assert key in P, key
    C.append(d)
    return d


def sec(tab, x, y, w, h, title=None):
    ART[tab].append(("sec", x, y, w, h))
    if title:
        text(tab, x + 16, y + 12, w - 32, 36, title, 29, "left")


def lcd(tab, x, y, w, h, kind="lcd"):
    ART[tab].append((kind, x, y, w, h))


def text(tab, x, y, w, h, s, fs, align="center"):
    ART[tab].append(("text", x, y, w, h, s, fs, align))


def title(tab, s, w=300):
    text(tab, 22, 8, w, 46, s, 35, "left")


def knob(tab, key, cx, cy, name="", size="L", bi=None, options=False, vw=136, labels_by=None, name_key=None):
    R, cell = KNOB[size]
    if bi is None:
        bi = key in BIPOLAR
    ny, vy = cy + R + 11, cy + R + 57
    if name:
        text(tab, cx - 110, ny, 220, 42, name, NAME_FS)
    if name_key:
        lcd(tab, cx - vw / 2, ny - 1, vw, 44, "win")
    lcd(tab, cx - vw / 2, vy, vw, 44, "win")
    if name_key:
        add(tab, "readout", name_key, x=int(cx - vw / 2), y=int(ny - 1), w=int(vw), h=44, size=26, align="center", own_lcd=False)
    return add(tab, "knob", key, cx=int(cx), cy=int(cy), size=size, bi=bi, opts=options, value=(int(cx - vw / 2), int(vy), int(vw), 44),
               labels_by=labels_by, label_box=(int(cx - vw / 2), int(ny - 1), int(vw), 44) if labels_by else None)


# ---- the names that depend on a type (the oscillator's, the effect's), short enough for raised letters under a knob
TYPE_FS = 31
SHORT = {"ANTI-ALIAS FILTER": "AA FILT", "ASYMMETRY": "ASYM", "ATTACK RATE": "ATTACK", "BASE PITCH": "PITCH", "BIAS FILTER": "BIAS FLT",
         "CLOCK RATE": "CLOCK", "CORRELATION": "CORREL", "ENV FOLLOW": "ENV FOL", "EXCIT LEVEL": "EXC LEV", "EXTRA NOISE": "NOISE",
         "FORWARD BIAS": "FWD BIAS", "LINEAR REGION": "LIN REG", "LPG RESPONSE": "LPG RESP", "M1/2 OFFSET": "M1/2 OFS",
         "M1/2 PHASE": "M1/2 PHS", "RECONSTRUCTION FILTER": "REC FILT", "RELEASE RATE": "RELEASE", "ROTOR RATE": "ROTOR", "SAW SHAPE": "SAW",
         "SENSITIVITY": "SENS", "SEPARATION": "SEPAR", "SHARPNESS": "SHARP", "SIDE LOW CUT": "SIDE LC", "SQUARE SHAPE": "SQUARE",
         "STRING 1 DECAY": "S1 DECAY", "STRING 2 DECAY": "S2 DECAY", "STRING 2 DETUNE": "S2 DET", "STRING BALANCE": "S BAL"}


def short(n):
    """upper case and at most 10 letters or so: Surge's words, shortened where they would not fit"""
    n = n.upper()
    for a, b in (("UNISON DETUNE", "UNI DET"), ("UNISON VOICES", "VOICES"), ("HORIZONTAL", "H"), ("VERTICAL", "V"), ("FREQUENCY", "FREQ"),
                 ("FEEDBACK", "FDBACK"), ("RESONANCE", "RES"), ("SATURATION", "SATUR"), ("DECAY TIME", "DECAY"), ("HF DAMPING", "HF DAMP"),
                 ("LF DAMPING", "LF DAMP"), ("DAMPING", "DAMP"), ("CROSSFEED", "X FEED"), ("CROSSOVER", "XOVER"), ("MODULATION", "MOD"),
                 ("THRESHOLD", "THRESH"), ("DIFFUSION", "DIFFUSE"), ("TRANSPOSE", "TRANSP"), ("BANDWIDTH", "BW"), ("POSITION", "POS"),
                 ("PRE-DELAY", "PREDELAY"), ("ROOM SHAPE", "ROOM"), ("RANDOMNESS", "RANDOM"), ("EXCITER", "EXCIT"), ("COMPRESSION", "COMP"),
                 ("PARAMETER", "PARAM"), ("STRENGTH", "STREN"), ("AMOUNT", "AMT"), ("CARRIER", "CARR"), ("MODULATOR", "MOD"), ("  ", " ")):
        n = n.replace(a, b)
    return SHORT.get(n, n)


def osc_names():
    """per oscillator type (option index), its seven parameters' names ("" where unused)"""
    # surge_facts.json has another type's names for these two (the dump read them too early); from Surge's sources
    fixed = {"Window": ["MORPH", "FORMANT", "WINDOW", "LOW CUT", "HIGH CUT", "UNI DET", "VOICES"],
             "Audio In": ["IN CHAN", "IN GAIN", "A CHAN", "A GAIN", "A MIX", "LOW CUT", "HIGH CUT"]}
    return [fixed.get(t["name"]) or [short(p["name"]) if p["ct"] else "" for p in t["params"]] for t in FACTS["osc_types"]]


def fx_names():
    """per fx_type option (Surge type, SurgeXXL's order), its twelve parameters' names"""
    import gen_params
    by_type, out = {t["type"]: t for t in FACTS["fx_types"]}, []
    for surge_type, _ in gen_params.FX_TYPES:
        t = by_type[surge_type]
        n = [short(p["name"]) if p["ct"] else "" for p in t["params"]]
        if surge_type == 14:   # Airwindows: Surge names the parameters after the chosen effect, live; here by number
            n = ["EFFECT"] + ["PARAM %d" % i for i in range(1, len(n))]
        out.append(n)
    return out


def type_names():
    return sorted({n for l in osc_names() + fx_names() for n in l if n})


BIPOLAR = {"osc_pitch", "sc_pan", "sc_width", "f1_env", "f2_env", "f1_ktrk", "f2_ktrk", "feedback", "f_balance", "lfo_deform",
           "mod_depth", "noise_color", "osc_octave", "lfo_amp", "ws_drive"} | {"seq_%d" % (i + 1) for i in range(16)}


def seg(tab, key, rects, texts=None, fs=KEY_FS):
    texts = texts or options(key)
    assert len(rects) == len(options(key)) == len(texts), key
    return add(tab, "seg", key, rects=rects, texts=texts, fs=fs)


def grid(x, y, w, h, cols, n, gx=8, gy=8):
    return [(x + (i % cols) * (w + gx), y + (i // cols) * (h + gy), w, h) for i in range(n)]


def key(tab, k, x, y, w, h, s, fs=KEY_FS):
    return add(tab, "key", k, x=x, y=y, w=w, h=h, text=s, fs=fs)


def readout(tab, k, x, y, w, h, size=30, align="left", own_lcd=True):
    if own_lcd:
        lcd(tab, x, y, w, h)
    return add(tab, "readout", k, x=x, y=y, w=w, h=h, size=size, align=align)


def popup(tab, k, x, y, w, h=50, size=30, cw=None, cols=None):
    lcd(tab, x, y, w, h)
    return add(tab, "popup", k, x=x, y=y, w=w, h=h, size=size, cw=cw or w, cols=cols)


def touch(tab, k, x, y, w, h=50, size=30):
    lcd(tab, x, y, w, h)
    return add(tab, "touch", k, x=x, y=y, w=w, h=h, size=size)


def scene_keys(tab):
    text(tab, 968, 8, 100, 46, "SCENE", 28)
    seg(tab, "scene", [(1076, 8, 88, 46), (1174, 8, 88, 46)])


Y1, Y2 = 159, 433              # the two knob rows of a page with two sections
S1, S2, SH = 76, 350, 266

# ---------------------------------------------------------------------------------------------------------- OSC
T = PAGE_IDS.index("osc")
title(T, "OSC", 90)
seg(T, "osc_sel", grid(112, 8, 62, 46, 3, 3))
key(T, "patch_prev", 336, 8, 62, 46, "<")
readout(T, "patch_browse", 406, 8, 354, 46, size=28)
key(T, "patch_next", 768, 8, 62, 46, ">")
key(T, "patch_load", 838, 8, 118, 46, "LOAD")
scene_keys(T)
sec(T, 14, S1, 264, 270, "TYPE")
popup(T, "osc_type", 30, 138, 232, 58, size=31)
key(T, "osc_keytrack", 30, 208, 232, 58, "KEYTRACK", 30)
key(T, "osc_retrig", 30, 276, 232, 58, "RETRIG", 30)
sec(T, 290, S1, 664, 270, "WAVETABLE")
lcd(T, 306, 134, 440, 198)
add(T, "touch", "wt", x=306, y=134, w=440, h=198, size=0)
readout(T, "wt_name", 318, 138, 416, 44, size=33, own_lcd=False)
readout(T, "wt_folder", 318, 180, 416, 32, size=24, own_lcd=False)
add(T, "picture", "wt_pic", x=346, y=216, w=360, h=106)
key(T, "wt_prev", 762, 134, 84, 60, "<")
key(T, "wt_next", 854, 134, 84, 60, ">")
key(T, "wt_cat_prev", 762, 203, 84, 60, "<<")
key(T, "wt_cat_next", 854, 203, 84, 60, ">>")
key(T, "wt_rescan", 762, 272, 176, 60, "RESCAN", 30)
sec(T, 966, S1, 300, 270)
knob(T, "osc_pitch", 1042, 163, "PITCH")
knob(T, "osc_octave", 1190, 163, "OCT", options=True)
sec(T, 14, 358, 1252, 258)
for i in range(7):
    knob(T, "osc_p%d" % (i + 1), 104 + i * 178.7, 428, labels_by="osc_type", vw=170)

# ---------------------------------------------------------------------------------------------------------- MIXER
T = PAGE_IDS.index("mixer")
title(T, "MIXER")
scene_keys(T)
CH = [("o1", "OSC 1"), ("o2", "OSC 2"), ("o3", "OSC 3"), ("r12", "RING 12"), ("r23", "RING 23"), ("noise", "NOISE"),
      ("pfg", "PRE FLT"), (None, "SCENE")]
for i, (k, name) in enumerate(CH):
    x0 = 14 + i * 157
    cx = x0 + 76
    sec(T, x0, S1, 152, 540)
    knob(T, "mix_%s" % k if k else "sc_volume", cx, 144, name)
    if k in (None, "pfg"):
        text(T, x0, 330, 152, 40, "GAIN" if k else "VOLUME", 28)
        continue
    key(T, "mute_%s" % k, x0 + 11, 318, 130, 56, "MUTE", 29)
    key(T, "solo_%s" % k, x0 + 11, 382, 130, 56, "SOLO", 29)
    seg(T, "route_%s" % k, [(x0 + 11, 446 + j * 55, 130, 50) for j in range(3)], ["FLT 1", "BOTH", "FLT 2"], fs=26)

# ---------------------------------------------------------------------------------------------------------- SCENE
T = PAGE_IDS.index("scene")
title(T, "SCENE MIX")
scene_keys(T)
sec(T, 14, S1, 1252, SH, "FM ROUTING")
seg(T, "fm_routing", grid(30, 140, 300, 74, 2, 4, gy=14), ["OFF", "2 > 1", "3 > 2 > 1", "2 > 1 < 3"], fs=32)
knob(T, "fm_depth", 790, Y1, "FM DEPTH", vw=170)
knob(T, "noise_color", 976, Y1, "NOISE", vw=170)
knob(T, "osc_drift", 1162, Y1, "DRIFT", vw=170)
sec(T, 14, S2, 1252, SH, "OUTPUT")
for i, (k, n) in enumerate((("sc_volume", "VOLUME"), ("sc_pan", "PAN"), ("sc_width", "WIDTH"))):
    knob(T, k, 790 + i * 186, Y2, n, vw=170)
readout(T, "patch_name", 30, 416, 608, 70, size=40)
text(T, 30, 500, 608, 40, "LOADED PATCH", 28, "left")

# ---------------------------------------------------------------------------------------------------------- FILTER
T = PAGE_IDS.index("filter")
title(T, "FILTER", 150)
text(T, 186, 8, 110, 46, "ROUTE", 28)
popup(T, "fb_config", 302, 8, 250, 46, cw=250)
text(T, 566, 8, 130, 46, "SHAPER", 28)
popup(T, "ws_type", 702, 8, 254, 46, cw=250)
scene_keys(T)
for n, y in ((1, S1), (2, S2)):
    sec(T, 14, y, 940, SH, "FILTER %d" % n)
    popup(T, "f%d_type" % n, 30, y + 60, 232, 56, cw=290)
    text(T, 30, y + 126, 90, 56, "SUB", 28, "left")
    touch(T, "f%d_subtype" % n, 104, y + 126, 158, 56, size=27)
    for i, (k, lab) in enumerate((("cutoff", "CUTOFF"), ("res", "RES"), ("env", "EG AMT"), ("ktrk", "KEYTRK"))):
        knob(T, "f%d_%s" % (n, k), 356 + i * 166, y + 83, lab, vw=152)
key(T, "f2_linkres", 30, S2 + 194, 112, 58, "LINK")
key(T, "f2_offset", 150, S2 + 194, 112, 58, "OFFS")
sec(T, 966, S1, 300, 540)
for x, y, k, lab in ((1042, Y1, "feedback", "FDBACK"), (1190, Y1, "f_balance", "BAL"), (1042, Y2, "highpass", "HIPASS"),
                     (1190, Y2, "ws_drive", "DRIVE")):
    knob(T, k, x, y, lab, vw=140)

# ---------------------------------------------------------------------------------------------------------- ENV
T = PAGE_IDS.index("env")
title(T, "ENVELOPES")
scene_keys(T)
for pre, name, y in (("aeg", "AMP", S1), ("feg", "FILTER", S2)):
    sec(T, 14, y, 1252, SH, name)
    seg(T, "%s_mode" % pre, [(28, y + 66, 172, 76), (28, y + 156, 172, 76)], ["DIGITAL", "ANALOG"], fs=30)
    for i, (k, lab) in enumerate((("a", "ATTACK"), ("d", "DECAY"), ("s", "SUSTAIN"), ("r", "RELEASE"))):
        knob(T, "%s_%s" % (pre, k), 288 + i * 154, y + 83, lab, vw=142)
    for i, (k, lab) in enumerate((("ash", "A SHP"), ("dsh", "D SHP"), ("rsh", "R SHP"))):
        knob(T, "%s_%s" % (pre, k), 912 + i * 140, y + 93, lab, size="M", options=True, vw=132)

# ---------------------------------------------------------------------------------------------------------- LFO
T = PAGE_IDS.index("lfo")
title(T, "LFO", 90)
seg(T, "lfo_sel", grid(112, 8, 132, 46, 6, 6), ["LFO 1", "LFO 2", "LFO 3", "S-LFO 1", "S-LFO 2", "S-LFO 3"], fs=27)
scene_keys(T)
sec(T, 14, S1, 1252, SH)
text(T, 30, S1 + 14, 110, 50, "SHAPE", 28, "left")
popup(T, "lfo_shape", 150, S1 + 14, 250, 52, cw=250)
text(T, 30, S1 + 78, 110, 50, "TRIG", 28, "left")
popup(T, "lfo_trig", 150, S1 + 78, 250, 52, cw=250)
key(T, "lfo_uni", 30, S1 + 146, 370, 56, "UNIPOLAR", 30)
text(T, 30, S1 + 212, 370, 42, "STEPS: SEE STEP SEQ", 26, "left")
for i, (k, lab) in enumerate((("lfo_rate", "RATE"), ("lfo_phase", "PHASE"), ("lfo_amp", "AMOUNT"), ("lfo_deform", "DEFORM"))):
    knob(T, k, 520 + i * 206, Y1, lab, vw=170)
sec(T, 14, S2, 1252, SH)
for i, k in enumerate(("delay", "attack", "hold", "decay", "sustain", "release")):
    knob(T, "lfo_%s" % k, 124 + i * 206, Y2, k.upper(), vw=170)

# ---------------------------------------------------------------------------------------------------------- STEP SEQ
T = PAGE_IDS.index("stepseq")
title(T, "STEPS", 120)
seg(T, "lfo_sel", grid(146, 8, 118, 46, 6, 6, gx=6), ["LFO 1", "LFO 2", "LFO 3", "S-LFO 1", "S-LFO 2", "S-LFO 3"], fs=26)
text(T, 896, 8, 96, 46, "START", 27)
touch(T, "seq_start", 996, 8, 84, 46, size=31)
text(T, 1088, 8, 76, 46, "END", 27)
touch(T, "seq_end", 1168, 8, 94, 46, size=31)
for r in range(2):
    sec(T, 14, (S1, S2)[r], 1252, SH)
    for i in range(8):
        knob(T, "seq_%d" % (r * 8 + i + 1), 94 + i * 156, (Y1, Y2)[r], str(r * 8 + i + 1), vw=136)

# ---------------------------------------------------------------------------------------------------------- MOD
T = PAGE_IDS.index("mod")
title(T, "MODULATION")
scene_keys(T)
sec(T, 14, S1, 940, SH, "TARGET")
readout(T, "mod_target", 30, S1 + 58, 908, 74, size=38)
key(T, "mod_learn", 30, S1 + 148, 446, 60, "LEARN", 32)
key(T, "mod_clear", 492, S1 + 148, 446, 60, "CLEAR", 32)
readout(T, "mod_info", 30, S1 + 216, 908, 40, size=26)
sec(T, 966, S1, 300, SH)
knob(T, "mod_depth", 1116, Y1, "DEPTH", vw=190)
sec(T, 14, S2, 1252, SH)
text(T, 30, S2 + 16, 220, 56, "ROUTING", 30, "left")
touch(T, "mod_slot", 220, S2 + 16, 400, 58, size=33)
text(T, 640, S2 + 16, 160, 56, "SOURCE", 30)
popup(T, "mod_src", 806, S2 + 16, 444, 58, size=33, cw=246, cols=5)
text(T, 30, S2 + 104, 1220, 40, "Tap ROUTING and turn the data wheel for the next one. Past the last is NEW.", 28, "left")
text(T, 30, S2 + 152, 1220, 40, "LEARN, then touch a control on any page: it becomes the target.", 28, "left")
text(T, 30, S2 + 200, 1220, 40, "CLEAR takes the routing shown away.", 28, "left")

# ---------------------------------------------------------------------------------------------------------- FX
T = PAGE_IDS.index("fx")
title(T, "FX", 60)
text(T, 84, 8, 80, 46, "SLOT", 28)
popup(T, "fx_sel", 170, 8, 110, 46, cw=110, cols=4)
popup(T, "fx_type", 294, 8, 330, 46, cw=246)
key(T, "fx_on", 638, 8, 110, 46, "ON")
text(T, 770, 8, 110, 46, "CHAIN", 28)
popup(T, "fx_bypass", 886, 8, 376, 46, cw=376)
for r in range(2):
    sec(T, 14, (S1, S2)[r], 1252, SH)
    for i in range(6):
        knob(T, "fx_p%d" % (r * 6 + i + 1), 119 + i * 208, (Y1, Y2)[r], labels_by="fx_type", vw=200)

# ---------------------------------------------------------------------------------------------------------- FX SLOTS
T = PAGE_IDS.index("fxslots")
title(T, "FX SLOTS", 200)
popup(T, "fx_type", 294, 8, 330, 46, cw=246)
key(T, "fx_on", 638, 8, 110, 46, "ON")
scene_keys(T)
sec(T, 14, S1, 616, 540)
for r, name in enumerate(("A INSERT", "B INSERT", "SEND", "GLOBAL")):
    text(T, 30, 88 + r * 131, 400, 38, name, 28, "left")
seg(T, "fx_sel", [(30 + (i % 4) * 148, 128 + (i // 4) * 131, 140, 68) for i in range(16)], fs=34)
sec(T, 642, S1, 624, SH)
sec(T, 642, S2, 624, SH)
for i in range(4):
    knob(T, "send_%d" % (i + 1), 722 + i * 155, Y1, "SEND %d" % (i + 1), vw=140)
    knob(T, "ret_%d" % (i + 1), 722 + i * 155, Y2, "RET %d" % (i + 1), vw=140)

# ---------------------------------------------------------------------------------------------------------- PATCHES
T = PAGE_IDS.index("patch")
title(T, "PATCH", 118)
seg(T, "pb_tab", [(152, 8, 152, 46), (311, 8, 170, 46), (488, 8, 90, 46), (585, 8, 98, 46), (690, 8, 86, 46)],
    ["FACTORY", "3RD PARTY", "MPE", "USER", "FAV"], fs=28)
key(T, "pb_folders", 792, 8, 142, 46, "FOLDER", 28)
readout(T, "pb_where", 942, 8, 324, 46, size=26)
lcd(T, 14, 76, 854, 540, "big")
for i in range(14):
    add(T, "row", "pb_row_%d" % (i + 1), x=22 + (i // 7) * 422, y=84 + (i % 7) * 75, w=416, h=73, index=i + 1)
sec(T, 880, 76, 386, 540)
lcd(T, 896, 90, 354, 144)
add(T, "touch", "patch", x=896, y=90, w=354, h=144, size=0)
readout(T, "pb_count", 908, 94, 330, 44, size=33, own_lcd=False)
readout(T, "patch_browse", 908, 138, 330, 50, size=36, own_lcd=False)
readout(T, "patch_cat", 908, 190, 330, 38, size=25, own_lcd=False)
for i, (k, s) in enumerate((("patch_prev", "<"), ("patch_next", ">"), ("pb_up", "PAGE UP"), ("pb_down", "PAGE DN"),
                            ("patch_load", "LOAD"), ("patch_save", "SAVE"), ("cat_prev", "FLD <"), ("cat_next", "FLD >"),
                            ("pb_letter", "A - Z"), ("pb_fav", "FAV"))):
    key(T, k, 896 + (i % 2) * 181, 246 + (i // 2) * 61, 173, 55, s, 29)
key(T, "pb_init", 896, 551, 354, 55, "INIT PATCH", 29)

# ---------------------------------------------------------------------------------------------------------- MACROS
T = PAGE_IDS.index("macros")
title(T, "MACROS", 180)
key(T, "patch_prev", 336, 8, 62, 46, "<")
readout(T, "patch_browse", 406, 8, 354, 46, size=28)
key(T, "patch_next", 768, 8, 62, 46, ">")
key(T, "patch_load", 838, 8, 118, 46, "LOAD")
scene_keys(T)
for r in range(2):
    sec(T, 14, (S1, S2)[r], 1252, SH)
    for i in range(4):
        n = r * 4 + i + 1
        knob(T, "macro_%d" % n, 170 + i * 313, (Y1, Y2)[r], name_key="macro_%d_name" % n, vw=290)

# ---------------------------------------------------------------------------------------------------------- VOICE
T = PAGE_IDS.index("voice")
title(T, "VOICE", 180)
key(T, "panic", 780, 8, 176, 46, "PANIC", 30)
scene_keys(T)
sec(T, 14, S1, 614, SH, "PLAY MODE")
seg(T, "play_mode", grid(30, S1 + 62, 188, 86, 3, 6, gx=9, gy=12), ["POLY", "MONO", "MONO ST", "MONO FP", "ST + FP", "LATCH"], fs=30)
sec(T, 640, S1, 626, SH, "SCENES")
seg(T, "scene_mode", grid(656, S1 + 62, 290, 86, 2, 4, gx=14, gy=12), ["SINGLE", "KEY SPLIT", "DUAL", "CH SPLIT"], fs=30)
sec(T, 14, S2, 1252, SH)
for i, (k, lab) in enumerate((("volume", "VOLUME"), ("poly_limit", "POLY"), ("portamento", "PORTA"), ("bend_up", "BEND UP"),
                              ("bend_dn", "BEND DN"), ("split_key", "SPLIT"))):
    knob(T, k, 119 + i * 208, Y2, lab, vw=170)

# ---------------------------------------------------------------------------------------------------------- Q-Links
# The first order of each page's knobs (8 per Q-Link bank); qlinks.json (the Q-Link Map) replaces it. "-": empty knob.
DEFAULT_QLINKS = {
    "osc": ["osc_p1", "osc_p2", "osc_p3", "osc_p4", "osc_p5", "osc_p6", "osc_p7", "osc_pitch",
            "wt", "osc_octave", "osc_type", "osc_sel", "osc_keytrack", "osc_retrig"],
    "mixer": ["mix_o1", "mix_o2", "mix_o3", "mix_noise", "mix_r12", "mix_r23", "mix_pfg", "sc_volume",
              "mute_o1", "mute_o2", "mute_o3", "mute_r12", "mute_r23", "mute_noise", "-", "-",
              "solo_o1", "solo_o2", "solo_o3", "solo_r12", "solo_r23", "solo_noise", "-", "-",
              "route_o1", "route_o2", "route_o3", "route_r12", "route_r23", "route_noise"],
    "scene": ["sc_pan", "sc_width", "sc_volume", "-", "fm_routing", "fm_depth", "noise_color", "osc_drift"],
    "filter": ["f1_cutoff", "f1_res", "f1_env", "f1_ktrk", "f2_cutoff", "f2_res", "f2_env", "f2_ktrk",
               "f1_type", "f1_subtype", "feedback", "f_balance", "highpass", "f2_type", "f2_subtype", "-",
               "fb_config", "ws_type", "ws_drive"],
    "env": ["aeg_a", "aeg_d", "aeg_s", "aeg_r", "feg_a", "feg_d", "feg_s", "feg_r",
            "aeg_ash", "aeg_dsh", "aeg_rsh", "aeg_mode", "feg_ash", "feg_dsh", "feg_rsh", "feg_mode"],
    "lfo": ["lfo_rate", "lfo_phase", "lfo_amp", "lfo_deform", "lfo_shape", "lfo_sel", "lfo_trig", "lfo_uni",
            "lfo_delay", "lfo_attack", "lfo_hold", "lfo_decay", "lfo_sustain", "lfo_release"],
    "stepseq": ["seq_%d" % (i + 1) for i in range(16)] + ["seq_start", "seq_end", "lfo_sel"],
    "mod": ["mod_depth", "mod_slot", "mod_src", "scene"],
    "fx": ["fx_on", "fx_type", "fx_p1", "fx_p2", "fx_p3", "fx_p4", "fx_p5", "fx_p6",
           "fx_bypass", "fx_sel", "fx_p7", "fx_p8", "fx_p9", "fx_p10", "fx_p11", "fx_p12"],
    "fxslots": ["send_1", "send_2", "send_3", "send_4", "ret_1", "ret_2", "ret_3", "ret_4"],
    "patch": ["patch", "pb_tab"],
    "macros": ["macro_%d" % (i + 1) for i in range(8)],
    "voice": ["volume", "poly_limit", "portamento", "bend_up", "bend_dn", "play_mode", "scene", "scene_mode", "split_key"],
}


def default_qlinks(tab):
    keys = DEFAULT_QLINKS[PAGE_IDS[tab]]
    have = set(c["key"] for c in controls(tab))
    for k in keys:
        assert k == "-" or k in have, "DEFAULT_QLINKS: %s is not on %s" % (k, TABS[tab])
    return list(keys)


def qlink_map_json():
    """qlinks.json as the Q-Link Map saves it (format "qlink-map 1"), from the present order of every page"""
    names = {}
    for c in C:
        names.setdefault(c["key"], P[c["key"]]["name"])
    out = {"plugin": "SurgeXXL", "format": "qlink-map 1", "pages": {}}
    for t, pid in enumerate(PAGE_IDS):
        order = qlink_order(t)
        out["pages"][pid] = {"name": TABS[t], "knobs": [
            {"n": i + 1, "qlinkPage": i // 8 + 1, "knob": i % 8 + 1, "key": None if k == "-" else k,
             "name": None if k == "-" else names[k]} for i, k in enumerate(order)]}
    return out


def controls(tab):
    return [c for c in C if c["tab"] == tab]


def qlink_order(tab):
    """the page's knob order (keys, "-" for an empty knob): qlinks.json, else the default"""
    allowed = set(c["key"] for c in controls(tab) if c["kind"] not in ("readout", "picture", "row") and P[c["key"]].get("type") != "trigger")
    if os.path.exists(QLINK_FILE):
        data = json.load(open(QLINK_FILE))
        pg = data.get("pages", {}).get(PAGE_IDS[tab])
        if pg:
            slots = []
            for k in sorted(pg["knobs"], key=lambda k: k["n"]):
                while len(slots) < k["n"] - 1:
                    slots.append("-")
                key = k.get("key") or "-"
                if key != "-" and key not in allowed:
                    raise SystemExit("qlinks.json: %s is not a control of %s" % (key, TABS[tab]))
                if key != "-" and key in slots:
                    raise SystemExit("qlinks.json: %s is on two knobs of %s" % (key, TABS[tab]))
                slots.append(key)
            while slots and slots[-1] == "-":
                slots.pop()
            return slots
    return default_qlinks(tab)


def qlink_pages(tab):
    """the page's Q-Link pages: 8 knobs each (the Force's eight Q-Link knobs), as BAZZLINE; "-" keeps a knob empty"""
    order = qlink_order(tab)
    pages = [order[i:i + 8] for i in range(0, len(order), 8)]
    return [p for p in pages if any(k != "-" for k in p)] or [[]]


def qlink_names(tab):
    n = len(qlink_pages(tab))
    return [TABS[tab] if n == 1 else "%s %d" % (TABS[tab], i + 1) for i in range(n)]


# ---------------------------------------------------------------------------------------------------------- layout.conf
def touch_box(c):
    """the control's touch area on the page (x, y, w, h)"""
    if c["kind"] == "knob":
        s = KNOB[c["size"]][1]
        return (c["cx"] - s // 2, c["cy"] - s // 2, s, s)
    return (c["x"], c["y"], c["w"], c["h"])


def layout_lines():
    L = ["# SurgeXXL -- page layout (mpc-vst-plugins layout.conf syntax: tools/shadow_skin.py, docs/SKIN_STUDIO.md).",
         "# GENERATED by tools/panel.py from its pages and qlinks.json: edit those, then run `python3 tools/panel.py --write`.",
         "# tools/panel_art.py then draws every page and control. Coordinates are Force Shadow pixels (y 86..714).",
         "theme_bg=101010", "theme_panel=101010", "theme_line=202020", "theme_ink=ffffff", "theme_accent=ff991f",
         "theme_lcd=140a03", ""]
    for t, name in enumerate(TABS):
        L.append("[tab %s]" % name)
        for c in controls(t):
            k = c["kind"]
            if k == "picture":
                continue
            if k == "seg":
                xs, ys = [r[0] for r in c["rects"]], [r[1] for r in c["rects"]]
                x0, y0 = min(xs), min(ys)
                x1, y1 = max(r[0] + r[2] for r in c["rects"]), max(r[1] + r[3] for r in c["rects"])
                L.append('enum_h cx=%d cy=%d w=%d h=%d label="" key=%s' % ((x0 + x1) // 2, (y0 + y1) // 2 + Y0, x1 - x0, y1 - y0,
                                                                         c["key"]))
                continue
            x, y, w, h = touch_box(c)
            cx, cy = x + w // 2, y + h // 2 + Y0
            if k in ("knob", "touch", "row"):
                L.append('knob cx=%d cy=%d r=20 label="" key=%s ns=0 bw=40' % (cx, cy, c["key"]))
            elif k == "key" and P[c["key"]].get("options"):
                L.append('toggle cx=%d cy=%d label="" key=%s ns=0 bw=%d' % (cx, cy, c["key"], w))
            elif k == "key":
                L.append('button cx=%d cy=%d label="%s" key=%s' % (cx, cy, c["key"], c["key"]))
            elif k == "popup":
                L.append('popup cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
            elif k == "readout":
                L.append('readout cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
        for name_, keys in zip(qlink_names(t), qlink_pages(t)):
            L.append('qlinks "%s" = %s' % (name_, ",".join(keys)))
        L.append("")
    return L


def main():
    if "--qlinks-json" in sys.argv:       # write qlinks.json from the present order (first time, or to reset it)
        json.dump(qlink_map_json(), open(QLINK_FILE, "w"), indent=1)
        print("panel: qlinks.json written")
        return
    out = "\n".join(layout_lines()) + "\n"
    path = os.path.join(ROOT, "layout.conf")
    if "--check" in sys.argv:
        if not os.path.exists(path) or open(path).read() != out:
            raise SystemExit("layout.conf is stale: run python3 tools/panel.py --write")
        return
    open(path, "w").write(out)
    print("panel: %d controls on %d pages -> layout.conf" % (len(C), len(TABS)))


if __name__ == "__main__":
    main()
