#!/usr/bin/env python3
"""SurgeXXL's pages: where every control sits on MPC's plugin screen (1280 x 628), and how it looks.

    python3 tools/panel.py --write     (writes layout.conf from this file and qlinks.json)
    python3 tools/panel.py --check     (fails when layout.conf is stale)

The look is InterzoneXXL's (Valley's sliders and Rogan knobs, VCV's switches, white section frames with their titles in
a white tab, Titillium Web lettering on #282828), with LXRXXL BAZZLINE's mixer faders and lit keys, as in the page
mockups. layout.conf only carries the tabs, one framework widget per control (so mpc-vst-plugins builds the skin's
skeleton: tabs, Q-Links, popups, readouts) and the Q-Links; tools/panel_art.py then draws every page and control from
the descriptions here. Coordinates are page pixels (x 0..1280, y 0..628); layout.conf's are Force Shadow pixels
(y + 86).

Q-Links come from qlinks.json, the file the SurgeXXL Q-Link Map saves (format "qlink-map 1", as BAZZLINE's): per page,
number n = Q-Link page (n-1)//16 + 1, knob bank ((n-1)//8)%2 + 1 (the Force's KNOBS button), knob (n-1)%8 + 1. A page
missing from it gets the default order (DEFAULT_QLINKS).
"""
import json
import math
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_params  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
Y0 = 86
W, H = 1280, 628
BG = (0x28, 0x28, 0x28)
QLINK_FILE = os.path.join(ROOT, "qlinks.json")
BANK = 8              # one knob bank: the Force's eight Q-Link knobs
QLINK_PAGE = 2 * BANK  # one Q-Link (sub-)page: MPC's 16 Q-Links, two knob banks the KNOBS button switches between

TABS = ["OSC", "MIXER", "FILTER", "ENV / LFO", "STEP SEQ", "MOD", "FX", "PATCH"]
PAGE_IDS = ["osc", "mixer", "filter", "envlfo", "stepseq", "mod", "fx", "patch"]

PARAMS = json.load(open(os.path.join(ROOT, "params.json")))["params"]
P = {p["key"]: p for p in PARAMS}
FACTS = json.load(open(os.path.join(ROOT, "tools", "surge_facts.json")))


def options(key):
    return P[key]["options"]


# ---------------------------------------------------------------------------------------------------- control helpers
# Every control: {"tab", "kind", "key", ...geometry...}. Kinds:
#   slider  Valley slider: x, y (top-left of its background), k (Valley px -> page px), handle colour, label (or
#           labels_by: a per-option label strip drawn by panel_art, see LABEL_STRIPS), value text under it
#   knob    Valley's orange Rogan knob: cx, cy, s (diameter), label; detents=True for an option list (one frame each)
#   ckss    VCV's CKSS switch (an Off/On option): x, y, k
#   fader   BAZZLINE's mixer fader: x, y, s (scale of its 40 x 182 px box)
#   lit     BAZZLINE's lit key (an Off/On option): x, y, size
#   seg     option buttons: rects [(x, y, w, h)] one per option, texts, font size; look="select": nothing drawn but an
#           orange frame round the selected one (a list's selected row, over its cell)
#   hslider a horizontal bipolar slider (the MOD list's DEPTH): x, y, w, h, value_rect (its value text), value_size
#   button  a trigger: x, y, w, h, text, style (dark / orange / red)
#   popup   a field that opens the option list (mpc-vst-plugins popup): x, y, w, h; face="TEXT": drawn as an orange
#           button (no value text); field="row": its box is part of the field, shown and hidden with it (when=)
#   readout live text: x, y, w, h, size, colour, align
#   wave    the live waveform: x, y, cols columns of col_w px, h tall (wf_1..wf_<cols>, one level per px)
#   modbar  pick mode's prompt bar (modulation from the page, gen_params mod_pick): x, y, w, h, texts [(x, y, w, s,
#           size, colour, align)], dims [("knob", cx, cy, s) | ("button", x, y, w, h, text)]: the dimmed stand-ins
#           drawn in its picture for controls shown only sometimes, ask (x, y, w, h): the panel over them while
#           mod_ask is On; shown while mod_mode is On, over the page, with its controls (when="mod_mode:On",
#           "mod_sel:On", "mod_has:On", "mod_ask:On"). A page with a modbar also gets the MOD triangle (the popup with tri=True)
#           and, from panel_art, a mark and a tap plate on each of its modulation targets (gen_params.MOD_TARGETS)
#   pop     value pop-overs (key: the option parameter that says which is up, 0 none, n gen_params.POP_KEYS[n - 1]): one
#           per keys[i], w wide, over that control's value text (its row, 12 px taller, at its size) and centred on it,
#           kept inside x0..x1 (default: the frame it is in)
C = []


def add(tab, kind, key, **kw):
    d = {"tab": tab, "kind": kind, "key": key}
    d.update(kw)
    assert key in P, key
    C.append(d)
    return d


def slider(tab, key, x, y, k, label="", colour="orange", fs=17, value=True, **kw):
    return add(tab, "slider", key, x=x, y=y, k=k, label=label, colour=colour, fs=fs, value=value, **kw)


def knob(tab, key, cx, cy, s, label="", fs=17, detents=False, value=True, **kw):
    return add(tab, "knob", key, cx=cx, cy=cy, s=s, label=label, fs=fs, detents=detents, value=value, **kw)


def seg(tab, key, rects, texts=None, fs=15):
    texts = texts or options(key)
    assert len(rects) == len(options(key)) == len(texts), key
    return add(tab, "seg", key, rects=rects, texts=texts, fs=fs)


def grid(x, y, w, h, cols, n, gx=6, gy=6):
    return [(x + (i % cols) * (w + gx), y + (i // cols) * (h + gy), w, h) for i in range(n)]


def button(tab, key, x, y, w, h, text, style="dark", fs=16):
    return add(tab, "button", key, x=x, y=y, w=w, h=h, text=text, style=style, fs=fs)


def readout(tab, key, x, y, w, h, size=20, colour="fb9013", align="left"):
    return add(tab, "readout", key, x=x, y=y, w=w, h=h, size=size, colour=colour, align=align)


def popup(tab, key, x, y, w, h, **kw):
    return add(tab, "popup", key, x=x, y=y, w=w, h=h, **kw)


# Pick mode: the MOD triangle in the top right corner of every page with modulation targets (gen_params.MOD_PAGES) opens
# that page's source list (gen_params.mod_list_key: MOD_LIST, 7 columns of 58 px tall cells under their headings, over
# the whole page below the triangle); a source picked shows the bar across the top (BAR): the prompt, then DEPTH, CLEAR
# and CL.ALL, and away from them DONE. DEPTH and CLEAR are shown while a routing is selected (mod_sel), CL.ALL while the
# source has one (mod_has); otherwise the bar's picture has them dimmed (the modbar's dims). CL.ALL's question (mod_ask)
# covers them (the modbar's ask) with THIS PAGE, ALL PAGES and CANCEL. mod_corner() builds the same corner and bar on
# every such page (after the page's own controls: main() checks that the bar and the triangle cover no modulation
# target, which pick mode must be able to tap). The bar may cover other controls while pick mode is on (ENV / LFO's
# LFO buttons, FX's slot buttons, MIXER's fader names): it starts at x 176, left of FILTER's Drive, so that its DEPTH
# knob is MOD_DEPTH_S px, big enough to turn with a finger.
MOD_LIST_GROUPS = [("MIDI", 6), ("MACROS", 8), ("ENVELOPES", 2), ("VOICE LFO", 6), ("SCENE LFO", 6),
                   ("RANDOM / MPE", 6), ("CC / KEYS", 6)]
MOD_LIST = {"x": 13, "y": 60, "cw": 170, "rh": 58, "gap": 8, "vgap": 6, "pad": 8, "head": 40}
MOD_BLUE = (0x4a, 0xa8, 0xff)
MOD_BAR_H = 70
MOD_TRI = 56
MOD_DEPTH_S = 60
BAR = (176, 2, 940, MOD_BAR_H)


def mod_corner(tab):
    """the MOD triangle and pick mode's bar on page tab"""
    popup(tab, gen_params.mod_list_key(tab), W - 2 - MOD_TRI, 0, MOD_TRI, MOD_TRI, tri=True)
    x, y, w, h = BAR
    by, bh = y + 9, h - 18                           # the buttons
    knob_cx, knob_cy, knob_s = x + 484, y + h // 2, MOD_DEPTH_S
    clear = (x + 620, by, 88, bh)
    clear_all = (x + 716, by, 88, bh)
    done = (x + w - 96, by, 86, bh)
    ask = (x + 390, y + 4, w - 394, h - 8)
    add(tab, "modbar", "mod_mode", x=x, y=y, w=w, h=h, ask=ask,
        texts=[(x + 382, knob_cy - 13, 60, "DEPTH", 20, (0xcf, 0xcf, 0xcf), "right")],
        dims=[("knob", knob_cx, knob_cy, knob_s), ("button",) + clear + ("CLEAR",),
              ("button",) + clear_all + ("CL.ALL",)])
    readout(tab, "mod_bar", x + 12, y + 4, 378, h - 8, size=38, colour="7cc4ff").update(when="mod_mode:On")
    knob(tab, "mod_depth", knob_cx, knob_cy, knob_s, "", value=True, value_side="right", vw=98, value_size=34,
         when="mod_sel:On")
    button(tab, "mod_clear", *clear, "CLEAR", style="red", fs=24).update(when="mod_sel:On")
    button(tab, "mod_clear_all", *clear_all, "CL.ALL", style="red", fs=24).update(when="mod_has:On")
    button(tab, "mod_done", *done, "DONE", style="orange", fs=26).update(when="mod_mode:On")
    ax = ask[0] + 10
    button(tab, "mod_clear_here", ax, by, 150, bh, "THIS PAGE", style="red", fs=24).update(when="mod_ask:On")
    button(tab, "mod_clear_every", ax + 160, by, 160, bh, "ALL PAGES", style="red", fs=24).update(when="mod_ask:On")
    button(tab, "mod_ask_cancel", x + w - 124, by, 114, bh, "CANCEL", style="dark", fs=24).update(when="mod_ask:On")


# Baked (static) artwork: frames with a title tab, sub-headers, text, LCD windows, lines.
ART = {t: [] for t in range(len(TABS))}


def frame(tab, x, y, w, h, title):
    ART[tab].append(("frame", x, y, w, h, title))


def header(tab, x, y, w, text):
    ART[tab].append(("header", x, y, w, text))


def text(tab, x, y, w, s, size=16, colour=(255, 255, 255), align="center"):
    ART[tab].append(("text", x, y, w, s, size, colour, align))


def text_ink(tab, cx, cy, s, size=16, colour=(255, 255, 255)):
    """lettering whose ink (not its font line box) is centred on (cx, cy)"""
    ART[tab].append(("ink", cx, cy, s, size, colour))


def dial_labels(tab, p, cx, cy, r, sweep, texts, size=26, colour=(255, 255, 255)):
    """an option knob's option names around it, each at r px out along the angle its frame's pointer points (the
    knob's frames: -sweep .. +sweep degrees from straight up, options evenly spaced, as panel_art.knob_frames)"""
    n = len(p["options"])
    assert len(texts) == n
    for i, s in enumerate(texts):
        a = math.radians(-sweep + 2 * sweep * i / (n - 1))
        text_ink(tab, cx + r * math.sin(a), cy - r * math.cos(a), s, size, colour)


def lcd(tab, x, y, w, h):
    ART[tab].append(("lcd", x, y, w, h))


def line(tab, x, y, w, h, colour=(0x3e, 0x3e, 0x3e)):
    ART[tab].append(("line", x, y, w, h, colour))


# ---------------------------------------------------------------------------------------------------------- 0 OSC
T = 0
# Sized for the Force's ~215 ppi screen (tools/text_audit.py): drawn lettering in Barlow Condensed, 22-30 px; live text
# (MPC font heights, ~1.52 x a font px): values 38-40, the wavetable name 56. The sliders are 100 px apart so their
# values and two-line names fit; the Pitch / Octave column gave up the room.
frame(T, 12, 26, 1256, 590, "OSCILLATORS")
line(T, 268, 52, 2, 540)
line(T, 980, 52, 2, 540)
header(T, 36, 50, 222, "OSC")
seg(T, "osc_sel", grid(36, 86, 70, 50, 3, 3), fs=30)
header(T, 36, 150, 222, "TYPE")
seg(T, "osc_type", grid(32, 186, 110, 36, 2, 12), fs=26)
add(T, "ckss", "osc_keytrack", x=66, y=474, k=3)
add(T, "ckss", "osc_retrig", x=182, y=474, k=3)
text(T, 32, 446, 110, "ON", 22, (0xcf, 0xcf, 0xcf))
text(T, 148, 446, 110, "ON", 22, (0xcf, 0xcf, 0xcf))
text(T, 32, 544, 110, "Keytrack", 26)
text(T, 148, 544, 110, "Retrigger", 26)
# the wavetable: name and folder, the live waveform, browsing
lcd(T, 292, 52, 668, 140)
readout(T, "wt_name", 302, 54, 380, 64, size=56)
readout(T, "wt_folder", 302, 118, 380, 40, size=40, colour="c97a1c")
# the selected oscillator's waveform, live: WAVE_COLS columns of col_w px, each a filmstrip of its levels (panel_art)
add(T, "wave", "wf_1", x=692, y=58, col_w=2, cols=gen_params.WAVE_COLS, h=gen_params.WAVE_LEVELS)
# a tap on it steps its speed (a clear button over it); the line under it: the speed and the plugin's timing
button(T, "wave_tap", 692, 58, 2 * gen_params.WAVE_COLS, gen_params.WAVE_LEVELS, "", style="clear")
readout(T, "wave_info", 692, 166, 2 * gen_params.WAVE_COLS, 25, size=28, colour="8a6a3a")
button(T, "wt_prev", 292, 202, 60, 44, "<", fs=30)
button(T, "wt_next", 358, 202, 60, 44, ">", fs=30)
button(T, "wt_cat_prev", 424, 202, 132, 44, "< FOLDER", fs=24)
button(T, "wt_cat_next", 562, 202, 132, 44, "FOLDER >", fs=24)
button(T, "wt_rescan", 700, 202, 120, 44, "RESCAN", fs=24)
knob(T, "wt", 932, 224, 44, "", value=False)
text(T, 830, 213, 72, "TABLE", 22, (0xcf, 0xcf, 0xcf), align="right")
# the type's seven parameters (their names per type, two lines: panel_art's per-type strips)
for i in range(7):
    slider(T, "osc_p%d" % (i + 1), 290 + i * 100, 262, 2.7, labels_by="osc_type", lfs=26, llines=2, lmaxw=96,
           value_size=38)
# a value MPC would cut ("Inharmo...") shown whole for a second after its slider is set, kept between the column lines
add(T, "pop", "value_pop", keys=["osc_p%d" % (i + 1) for i in range(7)], w=240, x0=274, x1=976)
knob(T, "osc_pitch", 1124, 140, 130, "Pitch", fs=30, value_size=40)
# Octave: its seven detents 45 degrees apart (not Rogan's +-149.4 sweep), so -2 / +2 sit level with the knob's centre
# and -3 / +3 on the diagonals; each option's number centred (by its ink) on the line its pointer points along
knob(T, "osc_octave", 1124, 404, 96, "", detents=True, value=False, sweep=135)
dial_labels(T, P["osc_octave"], 1124, 404, 80, 135, options("osc_octave"), 26)
text(T, 1064, 512, 120, "Octave", 30)

# ---------------------------------------------------------------------------------------------------------- 1 MIXER
# All pages are sized as the OSC page (tools/text_audit.py): lettering 22 px ALL CAPS or 24-26 px, values at MPC height
# 34-38, headers 24.
T = 1
DIM = (0xcf, 0xcf, 0xcf)
frame(T, 12, 26, 896, 590, "MIXER")
frame(T, 924, 26, 344, 590, "SCENE")
CH = [("o1", "OSC 1"), ("o2", "OSC 2"), ("o3", "OSC 3"), ("r12", "RING 1x2"), ("r23", "RING 2x3"), ("noise", "NOISE"),
      ("pfg", "PRE-FILTER")]
for i, (k, name) in enumerate(CH):
    x0 = 30 + i * 124
    if i:
        line(T, x0 - 7, 52, 2, 546, (0x3a, 0x3a, 0x3a))
    text(T, x0, 48, 112, name, 22)
    add(T, "fader", "mix_%s" % k, x=x0 + 26, y=84, s=1.5, lcd=(x0 + 4, 364, 104, 38), lcd_size=38)
    if k == "pfg":
        text(T, x0, 416, 112, "GAIN", 22, DIM)
        continue
    add(T, "lit", "mute_%s" % k, x=x0 + 10, y=414, size=40)
    add(T, "lit", "solo_%s" % k, x=x0 + 62, y=414, size=40)
    text(T, x0 - 4, 460, 68, "MUTE", 22, DIM)
    text(T, x0 + 48, 460, 68, "SOLO", 22, DIM)
    text(T, x0, 496, 112, "ROUTE", 22, DIM)
    seg(T, "route_%s" % k, [(x0 - 4, 524, 32, 44), (x0 + 30, 524, 52, 44), (x0 + 84, 524, 32, 44)], fs=22)
header(T, 944, 50, 304, "FM ROUTING")
seg(T, "fm_routing", grid(944, 88, 150, 40, 2, 4), fs=26)
knob(T, "fm_depth", 990, 238, 64, "FM Depth", fs=24, value_size=36)
knob(T, "noise_color", 1096, 238, 64, "Noise Color", fs=24, value_size=36)
knob(T, "osc_drift", 1202, 238, 64, "Osc Drift", fs=24, value_size=36)
header(T, 944, 344, 304, "OUTPUT")
text(T, 930, 380, 112, "VOLUME", 22)
add(T, "fader", "sc_volume", x=966, y=410, s=1.0, lcd=None)
knob(T, "sc_pan", 1112, 444, 64, "Pan", fs=24, value_size=36)
knob(T, "sc_width", 1210, 444, 64, "Width", fs=24, value_size=36)

# ---------------------------------------------------------------------------------------------------------- 2 FILTER
T = 2
frame(T, 12, 26, 860, 128, "CONFIG")
frame(T, 888, 26, 380, 128, "WAVESHAPER")
frame(T, 12, 190, 470, 426, "FILTER 1")
frame(T, 498, 190, 284, 426, "BLOCK")
frame(T, 798, 190, 470, 426, "FILTER 2")
seg(T, "fb_config", grid(30, 60, 98, 56, 8, 8), fs=26)
popup(T, "ws_type", 906, 60, 260, 56)
knob(T, "ws_drive", 1210, 84, 52, "", value=False)
text(T, 1160, 116, 100, "DRIVE", 22, DIM)
for n, x0 in ((1, 12), (2, 798)):
    popup(T, "f%d_type" % n, x0 + 18, 214, 250, 50)
    knob(T, "f%d_subtype" % n, x0 + 406, 236, 40, "", value=True, vw=90, value_size=30)
    text(T, x0 + 270, 228, 90, "SUB", 22, DIM, align="right")
    for i, (k, lab) in enumerate((("cutoff", "Cutoff"), ("res", "Resonance"), ("env", "FEG Amt"), ("ktrk", "Keytrack"))):
        slider(T, "f%d_%s" % (n, k), x0 + 32 + i * 110, 296, 2.3, lab, fs=26, value_size=36)
add(T, "pop", "value_pop", keys=["f1_subtype", "f2_subtype"], w=270)    # "High -> High -> High, Second"
add(T, "lit", "f2_linkres", x=818, y=572, size=34)
text(T, 858, 578, 150, "LINK RESONANCE", 22, align="left")
add(T, "lit", "f2_offset", x=1016, y=572, size=34)
text(T, 1056, 578, 210, "FILTER 2 OFFSET MODE", 22, align="left")
for i, (k, lab) in enumerate((("feedback", "Feedback"), ("f_balance", "Balance"), ("highpass", "Highpass"))):
    slider(T, k, 518 + i * 90, 296, 2.3, lab, colour="yellow", fs=24, value_size=32)

# ---------------------------------------------------------------------------------------------------------- 3 ENV / LFO
T = 3
frame(T, 12, 26, 616, 590, "ENVELOPES")
frame(T, 644, 26, 624, 590, "LFO")
# the two envelopes one above the other (side by side their eight sliders were too close for readable values)
for gi, (pre, title, col) in enumerate((("aeg", "AMP EG", "red"), ("feg", "FILTER EG", "yellow"))):
    y0 = 50 + gi * 286
    header(T, 30, y0, 580, title)
    for i, k in enumerate("adsr"):
        slider(T, "%s_%s" % (pre, k), 46 + i * 96, y0 + 38, 1.5, k.upper(), colour=col, fs=30, value_size=34)
    seg(T, "%s_mode" % pre, [(424, y0 + 40, 186, 40), (424, y0 + 86, 186, 40)], ["DIGITAL", "ANALOG"], fs=22)
    for i, (k, lab) in enumerate((("ash", "ATK"), ("dsh", "DEC"), ("rsh", "REL"))):
        text(T, 420, y0 + 138 + i * 48, 50, lab, 22, DIM, align="left")
        knob(T, "%s_%s" % (pre, k), 490, y0 + 150 + i * 48, 40, "", detents=True, value=True, value_side="right",
             vw=106, value_size=30)
seg(T, "lfo_sel", grid(660, 52, 94, 44, 6, 6, gx=5), fs=24)
seg(T, "lfo_shape", grid(660, 104, 113, 40, 5, 10), fs=24)
for i, (k, lab) in enumerate((("lfo_rate", "Rate"), ("lfo_phase", "Phase"), ("lfo_amp", "Amplitude"),
                              ("lfo_deform", "Deform"))):
    knob(T, k, 728 + i * 144, 252, 68, lab, fs=26, value_size=36)
text(T, 660, 368, 100, "TRIGGER", 22, DIM, align="left")
seg(T, "lfo_trig", [(760, 360, 98, 40), (864, 360, 122, 40), (992, 360, 96, 40)], fs=24)
add(T, "lit", "lfo_uni", x=1100, y=362, size=36)
text(T, 1144, 368, 108, "UNIPOLAR", 22, align="left")
header(T, 660, 414, 590, "LFO EG")
for i, k in enumerate(("delay", "attack", "hold", "decay", "sustain", "release")):
    slider(T, "lfo_%s" % k, 676 + i * 98, 450, 1.1, k.capitalize(), fs=24, value_size=32)

# ---------------------------------------------------------------------------------------------------------- 4 STEP SEQ
T = 4
frame(T, 12, 26, 1256, 590, "STEP SEQUENCER")
text(T, 30, 52, 600, "The selected LFO plays these steps", 22, DIM, align="left")
text(T, 30, 78, 600, "when its shape is Step Seq.", 22, DIM, align="left")
seg(T, "lfo_sel", grid(650, 50, 94, 44, 6, 6, gx=5), fs=24)
for i in range(16):
    slider(T, "seq_%d" % (i + 1), 34 + i * 74, 116, 2.5, str(i + 1), colour="orange", fs=26, bipolar=True,
           value_size=38)
knob(T, "seq_start", 480, 524, 50, "", value=True, value_size=32)
knob(T, "seq_end", 800, 524, 50, "", value=True, value_size=32)
text(T, 280, 512, 160, "LOOP START", 24, align="right")
text(T, 840, 512, 160, "LOOP END", 24, align="left")

# ---------------------------------------------------------------------------------------------------------- 5 MOD
# The edited scene's routings as a list (src/engine.cpp, The MOD list), as the desktop Surge XT's: ML_ROWS rows of
# number, SOURCE (a popup of the sources, MOD_LIST's grid: a pick re-routes the row), TARGET (a tap selects the row: a
# radio group over the target cells, lit round the selected one) and DEPTH (a horizontal slider, its value beside it);
# under them NEW (the MOD page's own source list: pick mode, the target tapped on another page), CLEAR (the selected
# row), CLEAR ALL (asks: YES / CANCEL), what was done (ml_info), and the rows shown with UP / DOWN. A row's controls are
# shown while it has a routing (ml_row_r). The rows' depths are the page's Q-Links.
T = 5
ML = {"x": 24, "y": 84, "rh": 58, "pitch": 64}
ML_COLS = {"num": (24, 56), "src": (88, 250), "tgt": (350, 452), "depth": (814, 300), "value": (1120, 140)}
ML_BAR_Y, ML_BAR_H = 546, 54


def ml_row_y(r):
    return ML["y"] + r * ML["pitch"]


frame(T, 12, 26, 1256, 590, "MODULATION")
for name, (x, w) in (("#", ML_COLS["num"]), ("SOURCE", ML_COLS["src"]), ("TARGET", ML_COLS["tgt"]),
                     ("DEPTH", ML_COLS["depth"])):
    text(T, x + (8 if name != "#" else 0), 46, w, name, 22, DIM, align="center" if name == "#" else "left")
line(T, 24, 78, 1232, 2, (0x4a, 0x4a, 0x4a))
for r in range(gen_params.ML_ROWS):
    y = ml_row_y(r)
    ART[T].append(("band", 20, y, 1240, ML["rh"]))      # the row's band (panel_art), empty or not
    n = r + 1
    readout(T, "ml_num_%d" % n, ML_COLS["num"][0], y, ML_COLS["num"][1], ML["rh"], size=34, colour="cfcfcf",
            align="center").update(when="ml_row_%d:On" % n)
    popup(T, "ml_src_%d" % n, ML_COLS["src"][0], y + 3, ML_COLS["src"][1], ML["rh"] - 6, when="ml_row_%d:On" % n,
          field="row")
    readout(T, "ml_tgt_%d" % n, ML_COLS["tgt"][0] + 6, y, ML_COLS["tgt"][1] - 12, ML["rh"], size=38,
            colour="ffffff").update(when="ml_row_%d:On" % n)
    add(T, "hslider", "ml_depth_%d" % n, x=ML_COLS["depth"][0], y=y, w=ML_COLS["depth"][1], h=ML["rh"],
        value_rect=(ML_COLS["value"][0], y, ML_COLS["value"][1], ML["rh"]), value_size=36,
        when="ml_row_%d:On" % n, qlink=True)
# the selection: a radio group over the target cells (a tap selects the row), the selected one outlined
add(T, "seg", "ml_sel", rects=[(ML_COLS["tgt"][0], ml_row_y(r), ML_COLS["tgt"][1], ML["rh"])
                               for r in range(gen_params.ML_ROWS)], texts=[""] * gen_params.ML_ROWS, fs=22,
    look="select", when="ml_row_1:On")
line(T, 24, ML_BAR_Y - 10, 1232, 2, (0x4a, 0x4a, 0x4a))
by, bh = ML_BAR_Y, ML_BAR_H
popup(T, gen_params.mod_list_key(T), 24, by, 130, bh, face="NEW")
button(T, "ml_clear", 164, by, 130, bh, "CLEAR", style="red", fs=26)
button(T, "ml_clear_all", 304, by, 170, bh, "CLEAR ALL", style="red", fs=26)
readout(T, "ml_info", 486, by, 470, bh, size=30, colour="7cc4ff")
button(T, "ml_yes", 740, by, 96, bh, "YES", style="red", fs=26).update(when="ml_ask:On")
button(T, "ml_no", 844, by, 112, bh, "CANCEL", style="dark", fs=26).update(when="ml_ask:On")
readout(T, "ml_pos", 960, by, 116, bh, size=30, colour="cfcfcf", align="center")
button(T, "ml_up", 1080, by, 84, bh, "UP", fs=26)
button(T, "ml_down", 1170, by, 90, bh, "DOWN", fs=26)

# ---------------------------------------------------------------------------------------------------------- 6 FX
T = 6
frame(T, 12, 26, 452, 590, "FX SLOTS")
frame(T, 480, 26, 788, 590, "EFFECT")
for r, name in enumerate(("A INSERT", "B INSERT", "SEND", "GLOBAL")):
    text(T, 26, 72 + r * 86, 92, name, 22, DIM, align="left")
seg(T, "fx_sel", grid(120, 52, 78, 64, 4, 16, gx=6, gy=22), fs=26)
header(T, 28, 384, 420, "SENDS (SCENE)")
for i in range(4):
    knob(T, "send_%d" % (i + 1), 80 + i * 104, 440, 44, "Send %d" % (i + 1), fs=22, value=False)
header(T, 28, 496, 420, "RETURNS")
for i in range(4):
    knob(T, "ret_%d" % (i + 1), 80 + i * 104, 552, 44, "Return %d" % (i + 1), fs=22, value=False)
popup(T, "fx_type", 500, 54, 300, 58)
add(T, "lit", "fx_on", x=944, y=64, size=38)
text(T, 990, 70, 60, "ON", 24, align="left")
for i in range(12):
    knob(T, "fx_p%d" % (i + 1), 560 + (i % 6) * 128, 192 + (i // 6) * 188, 76, "", labels_by="fx_type", value=True,
         lfs=24, llines=2, lmaxw=124, value_size=38, vw=124)
add(T, "pop", "value_pop", keys=["fx_p%d" % (i + 1) for i in range(12)], w=250)    # "Crunchy Groove Wear"
text(T, 500, 538, 200, "FX CHAIN", 22, DIM, align="left")
seg(T, "fx_bypass", grid(500, 564, 180, 42, 4, 4, gx=6), fs=24)

# ---------------------------------------------------------------------------------------------------------- 7 PATCH
T = 7
frame(T, 12, 26, 760, 590, "PATCH")
frame(T, 788, 26, 480, 590, "VOICE")
lcd(T, 30, 54, 724, 104)
readout(T, "patch_browse", 44, 56, 696, 64, size=56)
readout(T, "patch_cat", 44, 118, 696, 38, size=38, colour="c97a1c")
button(T, "patch_prev", 30, 168, 64, 48, "<", fs=30)
button(T, "patch_next", 100, 168, 64, 48, ">", fs=30)
button(T, "cat_prev", 176, 168, 110, 48, "< CAT", fs=24)
button(T, "cat_next", 292, 168, 110, 48, "CAT >", fs=24)
button(T, "patch_load", 470, 168, 130, 48, "LOAD", style="orange", fs=26)
button(T, "patch_save", 610, 168, 130, 48, "SAVE", fs=26)
knob(T, "patch", 434, 192, 34, "", value=False)
text(T, 30, 230, 120, "LOADED", 22, DIM, align="left")
readout(T, "patch_name", 124, 222, 630, 40, size=38, colour="ffffff")
header(T, 30, 268, 724, "MACROS")
for i in range(8):
    cx = 74 + i * 90
    knob(T, "macro_%d" % (i + 1), cx, 346, 66, "", value=True, value_dy=34, value_size=34)
    readout(T, "macro_%d_name" % (i + 1), cx - 44, 381, 88, 30, size=26, colour="ffffff", align="center")
header(T, 806, 50, 120, "SCENE")
seg(T, "scene", [(806, 86, 60, 44), (872, 86, 60, 44)], fs=26)
header(T, 960, 50, 290, "SCENE MODE")
seg(T, "scene_mode", grid(960, 86, 142, 38, 2, 4), ["Single", "Key Split", "Dual", "Ch. Split"], fs=26)
header(T, 806, 172, 444, "PLAY MODE")
seg(T, "play_mode", grid(806, 208, 143, 38, 3, 6), fs=26)
for i, (k, lab) in enumerate((("poly_limit", "Poly Limit"), ("portamento", "Portamento"), ("bend_up", "Bend Up"))):
    knob(T, k, 872 + i * 156, 336, 70, lab, fs=26, value_size=38)
for i, (k, lab) in enumerate((("volume", "Volume"), ("bend_dn", "Bend Down"), ("split_key", "Split Point"))):
    knob(T, k, 872 + i * 156, 472, 70, lab, fs=26, value_size=38)
button(T, "panic", 1010, 578, 220, 32, "PANIC", style="red", fs=24)

# ---------------------------------------------------------------------------------------------------------- MOD corners
for _t in gen_params.MOD_PAGES:
    mod_corner(_t)

# ---------------------------------------------------------------------------------------------------------- VOICE / PATCH
# The pop-over (src/engine.cpp, The pop-over): the triangle in every page's top left corner (vp_open) opens it over the
# whole page; panel_art draws its pictures (VP_ART: the header of all, the macro strip of BROWSE and VOICE, then
# BROWSE's, VOICE's or the keyboard's own parts), shown by vp_view, which take every touch the pop-over's controls don't.
# Its controls are on every page, with vp=True (panel_art: drawn over the pop-over's picture, not the page, shared by all
# pages) and view: "browse", "voice", "keys" or None (all). The header (vp_shown): the sub-page tabs (vp_page), the
# loaded patch, REVERT (vp_back; dimmed in the picture otherwise), OPTIONS (BROWSE's) and CLOSE.
# BROWSE: SOURCE, TYPE and the patches, VP_ROWS rows each, with a title row (the column's name, a page up / down; the
# patches' also the search field, its X, the count). panel_art adds what layout.conf can't say (vp_pads(): the same on
# every page): a touch pad over each row and title (pb<x>_tap_<r>, pb<x>_head; their value pb_nav: they take the data
# wheel), a scroll bar right of each column's rows (pb<x>_bar), and the pictures the engine shows by its parameters: the
# selected row's frame (pb<x>_sel), the patch rows' source boxes (pbp_kind_<r>), the frame round the wheel's column
# (pb_focus), the search's placeholder (pb_find_state), the OPTIONS panel (pb_opts, VP_OPTS) under its two switches.
# The keyboard (vp_view Keys, the search field's tap): the text, a line about it, the keys (kb_key; SHIFT's look by
# kb_shift, panel_art). The macros along the bottom of BROWSE and VOICE: BROWSE's don't take the data wheel (nofocus),
# so a tap on one leaves it on the browser.
VP_TRI = 56
VP_HEAD = 60                  # the header's height
VP_ROWS = gen_params.PB_ROWS
VP_COLS = {"s": (12, 286, "SOURCE"), "t": (308, 270, "TYPE"), "p": (588, 680, "PATCHES")}
VP_ROW_Y, VP_ROW_P, VP_ROW_H = 114, 55, 51
VP_BAR_W = 34                 # a column's scroll bar, right of its rows
VP_TITLE = (64, 44)           # the title row: y, height
VP_HEAD_W = {"s": 150, "t": 134, "p": 112}    # the title's pad (the column's name), from the column's left
VP_FIND = (704, 66, 260, 40)  # the search field
VP_INFO_W = 206               # a patch row's source / type, at its right
VP_MACRO_Y = 500              # the macro strip: from here to the bottom
VP_REVERT = (868, 8, 150, 44)
VP_OPTS = (628, 62, 640, 180)                 # the OPTIONS panel
VP_OPTS_ROWS = [("pb_group", "Group the patches by source"), ("pb_info", "Source and type on each patch")]
VP_KEYS_Y, VP_KEY_P, VP_KEY_H = 150, 94, 86   # the keyboard's rows
VP_ART = {"head": [], "browse": [], "voice": [], "keys": []}
VP_VIEW_WHEN = {"browse": "vp_view:Browse", "voice": "vp_view:Voice", "keys": "vp_view:Keys", None: "vp_shown:On"}


def vp_rows(x):
    """the rows of column x: [(x, y, w, h)] (left of its scroll bar)"""
    cx0, cw, _ = VP_COLS[x]
    return [(cx0, VP_ROW_Y + r * VP_ROW_P, cw - VP_BAR_W - 4, VP_ROW_H) for r in range(VP_ROWS)]


def vp_bar(x):
    """column x's scroll bar (x, y, w, h)"""
    cx0, cw, _ = VP_COLS[x]
    return (cx0 + cw - VP_BAR_W, VP_ROW_Y, VP_BAR_W, (VP_ROWS - 1) * VP_ROW_P + VP_ROW_H)


def vp_head(x):
    """column x's title pad (x, y, w, h)"""
    return (VP_COLS[x][0], VP_TITLE[0], VP_HEAD_W[x], VP_TITLE[1])


def vp_keys():
    """the keyboard's keys: [(x, y, w, h)], in kb_key's order (gen_params.KB_ROWS)"""
    unit = (W - 24 + 6) / 11.0
    out = []
    for r, row in enumerate(gen_params.KB_ROWS):
        u = 0
        for _, span in row:
            out.append((int(round(12 + u * unit)), VP_KEYS_Y + r * VP_KEY_P, int(round(span * unit - 6)), VP_KEY_H))
            u += span
    return out


def vp_corner(tab):
    """the VOICE / PATCH pop-over on page tab"""
    def vp(c, view=None, when=True):
        c.update(vp=True, view=view)
        if when:
            c["when"] = VP_VIEW_WHEN[view]
        return c

    vp(button(tab, "vp_open", 2, 0, VP_TRI, VP_TRI, "", style="clear"), when=False)
    vp(seg(tab, "vp_page", [(70, 6, 180, 48), (256, 6, 180, 48)], ["BROWSE", "VOICE"], fs=28))
    vp(readout(tab, "patch_name", 452, 4, 404, VP_HEAD - 8, size=40, colour="ffffff"))
    vp(button(tab, "vp_revert", *VP_REVERT, "REVERT", style="red", fs=26)).update(when="vp_back:On")
    vp(button(tab, "pb_opts_tap", 1026, 8, 102, 44, "OPTIONS", fs=22), "browse")
    vp(button(tab, "vp_close", 1136, 6, 132, 48, "CLOSE", style="orange", fs=28))
    ty, th = VP_TITLE
    for x, (cx0, cw, title) in VP_COLS.items():
        vp(button(tab, "pb%s_up" % x, cx0 + cw - 132, ty, 64, th, "UP", fs=22), "browse")
        vp(button(tab, "pb%s_dn" % x, cx0 + cw - 64, ty, 64, th, "DOWN", fs=22), "browse")
        for r, (rx, ry, rw, rh) in enumerate(vp_rows(x)):
            if x == "p":
                vp(readout(tab, "pbp_%d" % (r + 1), rx + 12, ry, rw - 24 - VP_INFO_W, rh, size=36, colour="ffffff"),
                   "browse")
                vp(readout(tab, "pbp_info_%d" % (r + 1), rx + rw - 12 - VP_INFO_W, ry, VP_INFO_W, rh, size=26,
                           colour="9a9a9a", align="right"), "browse")
                vp(readout(tab, "pbp_head_%d" % (r + 1), rx + 12, ry, rw - 24, rh, size=32, colour="fb9013"), "browse")
            else:
                vp(readout(tab, "pb%s_%d" % (x, r + 1), rx + 12, ry, rw - 24, rh, size=34, colour="e8e8e8"), "browse")
    # the patches' title row: the search field (a tap: the keyboard), its X, the count
    fx, fy, fw, fh = VP_FIND
    vp(readout(tab, "pb_find", fx + 40, fy, fw - 44, fh, size=30, colour="ffffff"), "browse")
    vp(button(tab, "pb_find_open", fx, fy, fw, fh, "", style="clear"), "browse")
    vp(button(tab, "pb_find_clear", fx + fw + 4, fy, 44, fh, "X", fs=24), "browse").update(when="pb_find_state:Text")
    vp(readout(tab, "pb_pos", fx + fw + 50, ty, 1132 - (fx + fw + 50) - 4, th, size=30, colour="cfcfcf", align="right"),
       "browse")
    # OPTIONS: its panel (panel_art) and its switches
    ox, oy, ow, oh = VP_OPTS
    for i, (key, _) in enumerate(VP_OPTS_ROWS):
        y = oy + 62 + i * 56
        vp(seg(tab, key, [(ox + ow - 236, y, 108, 46), (ox + ow - 122, y, 108, 46)], ["OFF", "ON"], fs=26),
           "browse").update(when="pb_opts:On")
    # the macros: the patch's name for each over it, the knob, its value beside it; BROWSE's leave the wheel where it is
    for view in ("browse", "voice"):
        for i in range(8):
            x0 = 12 + i * 157
            vp(readout(tab, "macro_%d_name" % (i + 1), x0 + 4, VP_MACRO_Y + 8, 149, 32, size=30, colour="ffffff",
                       align="center"), view)
            vp(knob(tab, "macro_%d" % (i + 1), x0 + 40, VP_MACRO_Y + 74, 60, "", value=True, value_side="right", vw=86,
                    value_size=32, nofocus=view == "browse"), view)
    # VOICE: the scenes, play mode (as PATCH's VOICE frame)
    vp(seg(tab, "scene", [(32, 134, 120, 60), (160, 134, 120, 60)], fs=36), "voice")
    vp(knob(tab, "split_key", 368, 160, 64, "Split Point", fs=24, value_size=32), "voice")
    vp(seg(tab, "scene_mode", grid(32, 298, 194, 52, 2, 4), ["Single", "Key Split", "Dual", "Ch. Split"], fs=28),
       "voice")
    vp(seg(tab, "play_mode", grid(472, 136, 252, 48, 3, 6), fs=28), "voice")
    for i, (k, lab) in enumerate((("poly_limit", "Poly Limit"), ("portamento", "Portamento"), ("bend_up", "Bend Up"),
                                  ("bend_dn", "Bend Down"), ("volume", "Volume"))):
        vp(knob(tab, k, 548 + i * 150, 318, 68, lab, fs=26, value_size=36), "voice")
    vp(button(tab, "panic", 1084, 436, 166, 46, "PANIC", style="red", fs=26), "voice")
    # the keyboard: the text and its line, the keys (option 0, none, has no key)
    vp(readout(tab, "kb_text", 28, 72, 880, 64, size=50, colour="ffffff"), "keys")
    vp(readout(tab, "kb_info", 912, 72, 344, 64, size=30, colour="cfcfcf", align="right"), "keys")
    keys = gen_params.KB_KEYS
    vp(add(tab, "seg", "kb_key", rects=vp_keys(), texts=keys, fss=[40 if len(k) == 1 else 28 for k in keys], fs=40,
           first=1), "keys")


# the pop-over's pictures (panel_art draws them under its controls)
VP_ART["head"] += [("line", 0, VP_HEAD, W, 2, (0x4a, 0x4a, 0x4a))]
for _v in ("browse", "voice"):
    VP_ART[_v] += [("line", 0, VP_MACRO_Y - 2, W, 2, (0x4a, 0x4a, 0x4a))]
for _x, (_cx, _cw, _title) in VP_COLS.items():
    VP_ART["browse"].append(("text", _cx + 4, 72, 200, _title, 24, (0xcf, 0xcf, 0xcf), "left"))
    for _r in vp_rows(_x):
        VP_ART["browse"].append(("band",) + _r)
VP_ART["browse"].append(("field",) + VP_FIND)
VP_ART["voice"] += [("frame", 12, 76, 424, 414, "SCENE"), ("frame", 452, 76, 816, 414, "PLAY"),
                    ("header", 32, 96, 248, "EDIT SCENE"), ("header", 32, 262, 388, "SCENE MODE"),
                    ("header", 472, 98, 776, "PLAY MODE")]
VP_ART["keys"] += [("lcd", 12, 70, W - 24, 68)]

for _t in range(len(TABS)):
    vp_corner(_t)

# ---------------------------------------------------------------------------------------------------------- Q-Links
# The first order of each page's knobs (16 per Q-Link page, two banks of 8); qlinks.json (the Q-Link Map) replaces it. "-": empty knob.
DEFAULT_QLINKS = {
    "osc": ["osc_p1", "osc_p2", "osc_p3", "osc_p4", "osc_p5", "osc_p6", "osc_p7", "osc_pitch",
            "wt", "osc_octave", "osc_type", "osc_sel", "osc_keytrack", "osc_retrig"],
    "mixer": ["mix_o1", "mix_o2", "mix_o3", "mix_noise", "mix_r12", "mix_r23", "mix_pfg", "sc_volume",
              "fm_depth", "noise_color", "osc_drift", "sc_pan", "sc_width", "fm_routing", "route_o1", "route_o2",
              "mute_o1", "mute_o2", "mute_o3", "mute_noise", "solo_o1", "solo_o2", "solo_o3", "solo_noise"],
    "filter": ["f1_cutoff", "f1_res", "f1_env", "f1_ktrk", "f2_cutoff", "f2_res", "f2_env", "f2_ktrk",
               "feedback", "f_balance", "highpass", "ws_drive", "f1_type", "f2_type", "ws_type", "fb_config",
               "f1_subtype", "f2_subtype"],
    "envlfo": ["aeg_a", "aeg_d", "aeg_s", "aeg_r", "feg_a", "feg_d", "feg_s", "feg_r",
               "lfo_rate", "lfo_phase", "lfo_amp", "lfo_deform", "lfo_shape", "lfo_sel", "lfo_trig", "lfo_uni",
               "lfo_delay", "lfo_attack", "lfo_hold", "lfo_decay", "lfo_sustain", "lfo_release", "aeg_mode",
               "feg_mode"],
    "stepseq": ["seq_%d" % (i + 1) for i in range(16)] + ["seq_start", "seq_end", "lfo_sel"],
    "mod": ["ml_depth_%d" % (r + 1) for r in range(gen_params.ML_ROWS)],
    "fx": ["fx_p1", "fx_p2", "fx_p3", "fx_p4", "fx_p5", "fx_p6", "fx_p7", "fx_p8",
           "fx_p9", "fx_p10", "fx_p11", "fx_p12", "fx_type", "fx_sel", "fx_on", "fx_bypass",
           "send_1", "send_2", "send_3", "send_4", "ret_1", "ret_2", "ret_3", "ret_4"],
    "patch": ["macro_%d" % (i + 1) for i in range(8)] + ["patch", "volume", "poly_limit", "portamento", "bend_up",
                                                         "bend_dn", "play_mode", "scene", "scene_mode", "split_key"],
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
            {"n": i + 1, "qlinkPage": i // QLINK_PAGE + 1, "bank": i // BANK % 2 + 1, "knob": i % BANK + 1,
             "key": None if k == "-" else k,
             "name": None if k == "-" else names[k]} for i, k in enumerate(order)]}
    return out


def controls(tab):
    return [c for c in C if c["tab"] == tab]


def qlink_order(tab):
    """the page's knob order (keys, "-" for an empty knob): qlinks.json, else the default"""
    allowed = set(c["key"] for c in controls(tab) if c["kind"] not in ("readout", "picture", "button", "wave", "pop",
                                                                         "modbar") and (not c.get("when") or c.get("qlink"))
                  and not c.get("tri") and not c.get("face") and c["key"] not in gen_params.ML_SRC_KEYS)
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
    """the page's Q-Link pages: 16 Q-Links each, knobs 1-8 on bank 1 and 9-16 on bank 2 (the Force's KNOBS button, the
    MPC One's Q-Link button, or a tap on a control switches banks); "-" keeps a knob empty"""
    order = qlink_order(tab)
    pages = [order[i:i + QLINK_PAGE] for i in range(0, len(order), QLINK_PAGE)]
    return [p for p in pages if any(k != "-" for k in p)] or [[]]


def qlink_names(tab):
    n = len(qlink_pages(tab))
    return [TABS[tab] if n == 1 else "%s %d" % (TABS[tab], i + 1) for i in range(n)]


# ---------------------------------------------------------------------------------------------------------- layout.conf
def touch_box(c):
    """the control's touch area on the page (x, y, w, h)"""
    k = c["kind"]
    if k == "slider":
        bw, bh = 22.8 * c["k"], 87.5 * c["k"]
        return (int(c["x"]), int(c["y"]), int(bw), int(bh))
    if k == "knob":
        s = c["s"]
        return (int(c["cx"] - s / 2), int(c["cy"] - s / 2), s, s)
    if k == "fader":
        return (c["x"], c["y"], int(40 * c["s"]), int(182 * c["s"]))
    if k == "ckss":
        return (c["x"], c["y"], int(14 * c["k"]), int(20.64 * c["k"]))
    if k == "lit":
        return (c["x"], c["y"], c["size"], c["size"])
    if k in ("button", "popup", "readout", "picture", "hslider"):
        return (c["x"], c["y"], c["w"], c["h"])
    if k == "wave":
        return (c["x"], c["y"], c["cols"] * c["col_w"], c["h"])
    raise SystemExit("touch_box: %s" % k)


def layout_lines():
    L = ["# SurgeXXL -- page layout (mpc-vst-plugins layout.conf syntax: tools/shadow_skin.py, docs/SKIN_STUDIO.md).",
         "# GENERATED by tools/panel.py from its pages and qlinks.json: edit those, then run `python3 tools/panel.py --write`.",
         "# tools/panel_art.py then draws every page and control. Coordinates are Force Shadow pixels (y 86..714).",
         "scale_names=1", "label_scale=1.0",
         "theme_bg=282828", "theme_panel=282828", "theme_line=ffffff", "theme_ink=ffffff", "theme_ink_dim=cfcfcf",
         "theme_ink_faint=6a6a6a", "theme_accent=f29a2e", "theme_accent_hi=ffffff", "theme_knob_face=1c1c1c",
         "theme_knob_ring=f29a2e", "theme_knob_dot=ffffff", "theme_bar=282828", "theme_seg_active=f29a2e",
         "theme_seg_inactive=1c1c1c", "theme_seg_active_tx=111111", "theme_btn_text=ffffff", "theme_tab_on=ffffff",
         "theme_tab_on_tx=111111", "theme_lcd=1c1c1c", "theme_box=1c1c1c", ""]
    for t, name in enumerate(TABS):
        L.append("[tab %s]" % name)
        for c in controls(t):
            k = c["kind"]
            if k in ("picture", "wave", "pop", "modbar"):
                continue
            n0 = len(L)
            if k == "seg":
                xs = [r[0] for r in c["rects"]]
                ys = [r[1] for r in c["rects"]]
                x0, y0 = min(xs), min(ys)
                x1 = max(r[0] + r[2] for r in c["rects"])
                y1 = max(r[1] + r[3] for r in c["rects"])
                L.append('enum_h cx=%d cy=%d w=%d h=%d label="" key=%s' % ((x0 + x1) // 2, (y0 + y1) // 2 + Y0,
                                                                         x1 - x0, y1 - y0, c["key"]))
                if c.get("vp"):          # (the pop-over's: hidden with it; MOD's row selection never had its when=)
                    L[-1] += " when=%s" % c["when"]
                continue
            x, y, w, h = touch_box(c)
            cx, cy = x + w // 2, y + h // 2 + Y0
            if k == "slider" or k == "fader":
                L.append('slider_v cx=%d cy=%d w=%d h=%d label="" key=%s ns=0 bw=%d' % (cx, cy, w, h, c["key"], w))
            elif k == "hslider":
                L.append('slider_h cx=%d cy=%d w=%d h=%d label="" key=%s ns=0 bw=%d' % (cx, cy, w, h, c["key"], w))
            elif k == "knob":
                L.append('knob cx=%d cy=%d r=%d label="" key=%s ns=0 bw=%d' % (cx, cy, max(8, w // 2), c["key"], w))
            elif k in ("ckss", "lit"):
                L.append('toggle cx=%d cy=%d label="" key=%s ns=0 bw=%d' % (cx, cy, c["key"], w))
            elif k == "button":
                L.append('button cx=%d cy=%d label="%s" key=%s' % (cx, cy, c["text"], c["key"]))
            elif k == "popup":
                L.append('popup cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
            elif k == "readout":
                L.append('readout cx=%d cy=%d w=%d h=%d key=%s' % (cx, cy, w, h, c["key"]))
            if c.get("when") and len(L) > n0:
                L[-1] += " when=%s" % c["when"]
        for name_, keys in zip(qlink_names(t), qlink_pages(t)):
            L.append('qlinks "%s" = %s' % (name_, ",".join(keys)))
        L.append("")
    return L


def check_mod_pages():
    """gen_params.MOD_TARGET_PAGE (the engine's: which page each target is on) against where the layout puts them"""
    for t in range(len(TABS)):
        for c in controls(t):
            if c["key"] in gen_params.MOD_TARGETS and not c.get("vp"):   # (the pop-over's are on every page)
                want = gen_params.MOD_TARGET_PAGE[gen_params.MOD_TARGETS.index(c["key"])]
                if want != t:
                    raise SystemExit("panel: %s is on page %d, gen_params.MOD_PAGE_PREFIX says %d" % (c["key"], t, want))
    names = [n.replace(" ", "") for n in gen_params.MOD_PAGE_NAMES]
    if names != [n.replace(" ", "") for n in TABS]:
        raise SystemExit("panel: gen_params.MOD_PAGE_NAMES %s are not the TABS" % gen_params.MOD_PAGE_NAMES)
    # the bar and the triangle cover no modulation target (a covered one couldn't be tapped in pick mode); other
    # controls they may cover
    for t in gen_params.MOD_PAGES:
        tri = next(touch_box(c) for c in controls(t) if c.get("tri"))
        for c in controls(t):
            if c["key"] not in gen_params.MOD_TARGETS or c.get("when") or c.get("vp"):
                continue
            for r in (c["rects"] if c["kind"] == "seg" else [touch_box(c)]):
                for name, b in (("bar", BAR), ("MOD triangle", tri)):
                    if r[0] < b[0] + b[2] and b[0] < r[0] + r[2] and r[1] < b[1] + b[3] and b[1] < r[1] + r[3]:
                        raise SystemExit("panel: the pick mode %s covers %s on %s" % (name, c["key"], TABS[t]))


def check_vp_corner():
    """the pop-over's triangle covers no control of any page (it is on top of them all)"""
    for t in range(len(TABS)):
        tri = next(touch_box(c) for c in controls(t) if c["key"] == "vp_open")
        for c in controls(t):
            if c.get("vp"):
                continue
            for r in (c["rects"] if c["kind"] == "seg" else [touch_box(c)] if c["kind"] not in ("pop", "modbar") else []):
                if r[0] < tri[0] + tri[2] and tri[0] < r[0] + r[2] and r[1] < tri[1] + tri[3] and tri[1] < r[1] + r[3]:
                    raise SystemExit("panel: the VOICE / PATCH triangle covers %s on %s" % (c["key"], TABS[t]))


def main():
    check_mod_pages()
    check_vp_corner()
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
