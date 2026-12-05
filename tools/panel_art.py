#!/usr/bin/env python3
"""Draw SurgeXXL's skin over the skeleton mpc-vst-plugins built from layout.conf.

    python3 tools/panel_art.py "<skin dir>/Plugin Skins"

For every page of tools/panel.py:
  - the background: #282828 with the white section frames and their title tabs, headers, lettering (Titillium Web
    SemiBold), the LCD windows, Valley's slider slots with their tick marks and BAZZLINE's fader boxes;
  - every control gets images of its own, drawn over exactly the part of the background it covers, and a definition of
    its own in TUI.json (per page, so a control shown on two pages can sit differently on each):
      Valley sliders (a filmstrip of the handle along its travel), Valley's orange Rogan knobs (VCV's sweep; one frame
      per option for an option knob), VCV's CKSS switch, BAZZLINE's fader (its white cap along the box) and lit keys,
      option buttons and trigger buttons with their lettering, live text (readouts, values) in place;
  - per-option pictures (MPC's IndexedEnabling, as BAZZLINE's display): the names of the selected oscillator type's
    seven parameters under its sliders, the selected FX type's parameter names under its twelve knobs;
  - the OSC page's live waveform: two filmstrips of levels that each column shows stacked, its highest (wf_N) and
    lowest (wb_N) level, which the engine sets (src/engine.cpp; wave_strips below). (The "picture" kind, a still per
    wavetable by tools/wt_art.py, is no longer on a page.)
Images nothing uses any more are deleted. Needs Pillow and cairosvg.

Filmstrips follow mpc-vst-plugins' device-checked layouts (docs/NOTES.md), as InterzoneXXL: a knob of 128 square frames has
numFrames 127 (stock), any other strip numFrames = its frame count (MPC slices height / numFrames), at most 12288 px tall.
"""
import copy
import io
import json
import math
import os
import sys

import cairosvg
from PIL import Image, ImageDraw, ImageFont, ImageOps

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402
import gen_params  # noqa: E402

ROOT = panel.ROOT
SS = 2                      # draw this many times larger, then scale down
MAX_STRIP = 12288
# The lettering drawn into the pictures: Barlow Condensed SemiBold, as tall as Titillium's letters at the same size in
# ~23 % less width, so it can be drawn bigger where space is tight (tools/text_audit.py measured the candidates,
# 2026-11-28). MPC draws the live text (values, readouts) itself, in Titillium Web: the only narrow choice it has.
FONT = os.path.join(ROOT, "art", "fonts", "BarlowCondensed-SemiBold.ttf")
LIVE_FONT = os.path.join(ROOT, "art", "fonts", "TitilliumWeb-SemiBold.ttf")
BG = panel.BG
ORANGE = (0xf2, 0x9a, 0x2e)
SEG_OFF = (0x1c, 0x1c, 0x1c)
INK = (255, 255, 255)
INK_DIM = (0xcf, 0xcf, 0xcf)
VALUE_COLOUR = "ffcfcfcf"
LCD_FILL = (0x12, 0x12, 0x12)
BAND_FILL = (0x31, 0x31, 0x31)      # the MOD list's rows
WAVE_FILL = (0x5a, 0x37, 0x0c)       # the live waveform: between the curve and zero, the curve, the zero line
WAVE_TIP = (0xfb, 0x90, 0x13)
WAVE_ZERO = (0x34, 0x34, 0x34)
ROGAN_SWEEP = 0.83 * math.pi
WT_PICTURES = os.environ.get("SXXL_WT_PICTURES", "1") != "0"

# Valley's widgets (InterzoneXXL tools/panel.py), sizes in Valley's panel px
SLIDER = {"bg": "valleySliderBackground.svg", "bg_size": (22.8, 87.5), "handle_size": (12.0, 29.9)}
HANDLE = {"orange": "sliderOrange.svg", "green": "sliderGreen.svg", "red": "sliderRed.svg",
          "yellow": "sliderYellow.svg", "blue": "sliderBlue.svg"}
TRAVEL = (1.5, 61.5)        # the handle's top: Valley's slider, top .. bottom
KNOB = ("v2/Med/Rogan1PSMed-bg.svg", "v2/Med/Rogan1PSOrangeMed.svg", "v2/Med/Rogan1PSOrangeMed-fg.svg")
CKSS = ("CKSS_0.svg", "CKSS_1.svg")
FADER_BOX = (40, 182)       # BAZZLINE's LEVEL slider box (art/bazzline/fader_box.png) and its channel inside it
FADER_CHANNEL = (13, 16, 12, 151)
THUMB = (14, 25)


def art(*p):
    return os.path.join(ROOT, "art", *p)


_svg = {}


def svg(path, w, h):
    w, h = max(1, int(round(w))), max(1, int(round(h)))
    k = (path, w, h)
    if k not in _svg:
        _svg[k] = Image.open(io.BytesIO(cairosvg.svg2png(url=path, output_width=w, output_height=h))).convert("RGBA")
    return _svg[k]


_fonts = {}


def font(px):
    px = int(round(px))
    if px not in _fonts:
        _fonts[px] = ImageFont.truetype(FONT, px)
    return _fonts[px]


def paste(img, layer, x, y):
    xi, yi = int(round(x)), int(round(y))
    sx0, sy0 = max(0, -xi), max(0, -yi)
    sx1, sy1 = min(layer.size[0], img.size[0] - xi), min(layer.size[1], img.size[1] - yi)
    if sx1 > sx0 and sy1 > sy0:
        img.alpha_composite(layer.crop((sx0, sy0, sx1, sy1)), (xi + sx0, yi + sy0))


# Every piece of lettering drawn, for tools/text_audit.py (build/skin_texts.json): page, string, font px, where it is
# anchored (ax: its left, centre or right x; cy: its centre y) and the box it has to fit in, if any.
TEXTS = []
PAGE = [None]


HEADER_PX = 24      # section headers (OSC, TYPE, FM ROUTING ...): ALL CAPS, ~2 mm on a Force
SQUEEZE = 0.85      # lettering too wide for its place is narrowed to no less than this, then cut


def log_text(kind, s, px, align, ax, cy, box=None, page=None, squeeze=1.0):
    TEXTS.append({"page": PAGE[0] if page is None else page, "kind": kind, "text": s, "px": px, "align": align,
                  "ax": ax, "cy": cy, "box": box, "squeeze": round(squeeze, 3)})


def text_at(d, x, y, w, s, size, colour, align="center", kind="text"):
    """lettering in page px (x, y top-left of its line box, w wide), drawn at SS"""
    log_text(kind, s, size, align, {"center": x + w / 2, "right": x + w}.get(align, x), y + size * 0.65)
    f = font(size * SS)
    if align == "center":
        d.text(((x + w / 2) * SS, (y + size * 0.65) * SS), s, font=f, fill=colour, anchor="mm")
    elif align == "right":
        d.text(((x + w) * SS, (y + size * 0.65) * SS), s, font=f, fill=colour, anchor="rm")
    else:
        d.text((x * SS, (y + size * 0.65) * SS), s, font=f, fill=colour, anchor="lm")


# ------------------------------------------------------------------------------------------------ page backgrounds
def draw_art(d, item):
    kind = item[0]
    if kind == "frame":
        _, x, y, w, h, title = item
        d.rectangle((x * SS, y * SS, (x + w) * SS - 1, (y + h) * SS - 1), outline=INK, width=3 * SS)
        f = font(24 * SS)
        tw = d.textlength(title, font=f) / SS
        tx = x + (w - tw) / 2 - 22
        d.rectangle((tx * SS, (y - 18) * SS, (tx + tw + 44) * SS, (y + 18) * SS), fill=INK)
        d.text(((x + w / 2) * SS, y * SS), title, font=f, fill=(0x11, 0x11, 0x11), anchor="mm")
        log_text("frame title", title, 24, "center", x + w / 2, y, [tx, y - 18, tw + 44, 36])
    elif kind == "header":
        _, x, y, w, s = item
        text_at(d, x, y, w, s, HEADER_PX, INK, "left", kind="header")
        d.rectangle((x * SS, (y + 26) * SS, (x + w) * SS, (y + 27) * SS - 1), fill=INK)
    elif kind == "text":
        _, x, y, w, s, size, colour, align = item
        text_at(d, x, y, w, s, size, colour, align)
    elif kind == "ink":
        _, cx, cy, s, size, colour = item
        f = font(size * SS)
        l, t, r, b = d.textbbox((0, 0), s, font=f, anchor="ls")
        log_text("text", s, size, "center", cx, cy)
        d.text((cx * SS - (l + r) / 2, cy * SS - (t + b) / 2), s, font=f, fill=colour, anchor="ls")
    elif kind == "band":                 # a row of the MOD list
        _, x, y, w, h = item
        d.rounded_rectangle((x * SS, y * SS, (x + w) * SS, (y + h) * SS), radius=4 * SS, fill=BAND_FILL)
    elif kind == "field":                # the browser's search field: a dark box, a magnifier at its left
        _, x, y, w, h = item
        d.rounded_rectangle((x * SS, y * SS, (x + w) * SS, (y + h) * SS), radius=5 * SS, fill=LCD_FILL,
                            outline=(0x5a, 0x5a, 0x5a), width=2 * SS)
        cx, cy, r = x + 18, y + h / 2 - 3, 8
        d.ellipse(((cx - r) * SS, (cy - r) * SS, (cx + r) * SS, (cy + r) * SS), outline=INK_DIM, width=3 * SS)
        d.line(((cx + 6) * SS, (cy + 6) * SS, (cx + 13) * SS, (cy + 13) * SS), fill=INK_DIM, width=4 * SS)
    elif kind == "lcd":
        _, x, y, w, h = item
        d.rounded_rectangle((x * SS, y * SS, (x + w) * SS, (y + h) * SS), radius=4 * SS, fill=LCD_FILL,
                            outline=(0x0a, 0x0a, 0x0a), width=2 * SS)
    elif kind == "line":
        _, x, y, w, h, colour = item
        d.rectangle((x * SS, y * SS, (x + w) * SS - 1, (y + h) * SS - 1), fill=colour)


def slider_geom(c):
    k = c["k"]
    bw, bh = SLIDER["bg_size"][0] * k, SLIDER["bg_size"][1] * k
    hw, hh = SLIDER["handle_size"][0] * k, SLIDER["handle_size"][1] * k
    hx = 5.4 * k
    return bw, bh, hw, hh, hx


def draw_slider_slot(img, c):
    """the static part: the dark slab, the tick marks either side, Valley's slider background"""
    d = ImageDraw.Draw(img)
    k = c["k"]
    bw, bh, hw, hh, hx = slider_geom(c)
    x, y = c["x"], c["y"]
    d.rounded_rectangle(((x + hx - 4) * SS, y * SS, (x + hx + hw + 4) * SS, (y + bh) * SS), radius=4 * SS,
                        fill=(0x1b, 0x1b, 0x1b))
    t0, t1 = (TRAVEL[0] + 14.95) * k, (TRAVEL[1] + 14.95) * k
    tl, g = 3.4 * k, 1.6 * k
    for i in range(11):
        ty = y + t0 + (t1 - t0) * i / 10
        long_ = i in (0, 5, 10) or c.get("bipolar") and i == 5
        ext = tl * (1.5 if long_ else 1.0)
        for x0 in (x + hx - 4 - g - ext, x + hx + hw + 4 + g):
            d.rectangle((x0 * SS, (ty - 1.5) * SS, (x0 + ext) * SS, (ty + 1.5) * SS), fill=INK)
    paste(img, svg(art("valley", SLIDER["bg"]), bw * SS, bh * SS), x * SS, y * SS)


def draw_fader_box(img, c):
    s = c["s"]
    box = Image.open(art("bazzline", "fader_box.png")).convert("RGBA")
    box = box.resize((int(FADER_BOX[0] * s * SS), int(FADER_BOX[1] * s * SS)), Image.LANCZOS)
    paste(img, box, c["x"] * SS, c["y"] * SS)
    if c.get("lcd"):
        x, y, w, h = c["lcd"]
        ImageDraw.Draw(img).rounded_rectangle((x * SS, y * SS, (x + w) * SS, (y + h) * SS), radius=4 * SS,
                                              fill=LCD_FILL, outline=(0x0a, 0x0a, 0x0a), width=2 * SS)


# ------------------------------------------------------------------------------------------------ control images
def crop(page_img, box):
    x, y, w, h = box
    return page_img.crop((int(x * SS), int(y * SS), int((x + w) * SS), int((y + h) * SS)))


def down(img, w, h):
    return img.resize((int(w), int(h)), Image.LANCZOS).convert("RGB")


def down_a(img, w, h):
    """down() keeping the alpha (a picture over others)"""
    return img.resize((int(w), int(h)), Image.LANCZOS)


def strip(frames, alpha=False):
    w, h = frames[0].size
    out = Image.new("RGBA" if alpha else "RGB", (w, h * len(frames)), (0, 0, 0, 0) if alpha else (0, 0, 0))
    for i, f in enumerate(frames):
        out.paste(f, (0, i * h))
    return out


def slider_frames(page_img, c):
    bw, bh, hw, hh, hx = slider_geom(c)
    box = (c["x"], c["y"], bw, bh)
    base = crop(page_img, box)
    n = max(2, min(128, MAX_STRIP // int(bh)))
    handle = svg(art("valley", HANDLE[c["colour"]]), hw * SS, hh * SS)
    frames = []
    for i in range(n):
        v = i / float(n - 1)
        cell = base.copy()
        top = (TRAVEL[1] + (TRAVEL[0] - TRAVEL[1]) * v) * c["k"]
        paste(cell, handle, hx * SS, top * SS)
        frames.append(down(cell, bw, bh))
    return box, frames


def knob_frames(page_img, c, nopts):
    s = c["s"]
    box = (c["cx"] - s / 2, c["cy"] - s / 2, s, s)
    base = crop(page_img, box)
    layers = [svg(art("valley", p), s * SS, s * SS) for p in KNOB]
    if c.get("detents"):
        values = [i / float(nopts - 1) for i in range(nopts)]
    else:
        n = max(16, min(128, MAX_STRIP // int(s)))
        values = [i / float(n - 1) for i in range(n)]
    sweep = math.radians(c["sweep"]) if "sweep" in c else ROGAN_SWEEP    # panel.dial_labels: the same angles
    frames = []
    for v in values:
        cell = base.copy()
        angle = -sweep + 2 * sweep * v
        paste(cell, layers[0], 0, 0)
        paste(cell, layers[1].rotate(-math.degrees(angle), resample=Image.BICUBIC), 0, 0)
        paste(cell, layers[2], 0, 0)
        frames.append(down(cell, s, s))
    return box, frames


def fader_frames(page_img, c):
    s = c["s"]
    w, h = FADER_BOX[0] * s, FADER_BOX[1] * s
    box = (c["x"], c["y"], w, h)
    base = crop(page_img, box)
    thumb = Image.open(art("bazzline", "thumb_v.png")).convert("RGBA")
    thumb = thumb.resize((int(THUMB[0] * s * SS), int(THUMB[1] * s * SS)), Image.LANCZOS)
    n = max(2, min(128, MAX_STRIP // int(h)))
    cx, cy, cw, ch = FADER_CHANNEL
    frames = []
    for i in range(n):
        v = i / float(n - 1)
        cell = base.copy()
        centre = (cy + ch * (1 - v)) * s
        paste(cell, thumb, (cx + cw / 2.0 - THUMB[0] / 2.0) * s * SS, (centre - THUMB[1] * s / 2.0) * SS)
        frames.append(down(cell, w, h))
    return box, frames


def ckss_images(page_img, c):
    k = c["k"]
    w, h = 14 * k, 20.64 * k
    box = (c["x"], c["y"], w, h)
    out = []
    for f in CKSS:
        cell = crop(page_img, box)
        paste(cell, svg(art("vcv", f), w * SS, h * SS), 0, 0)
        out.append(down(cell, w, h))
    return box, out


def lit_images(page_img, c):
    sz = c["size"]
    box = (c["x"], c["y"], sz, sz)
    key = Image.open(art("bazzline", "btn_lit_small.png")).convert("RGBA").resize((sz * SS, sz * SS), Image.LANCZOS)
    grey = ImageOps.grayscale(key)
    alpha = key.split()[3]
    off = ImageOps.colorize(grey, black=(18, 18, 18), white=(215, 215, 215)).convert("RGBA")
    on = ImageOps.colorize(grey, black=(60, 22, 0), white=(255, 214, 150)).convert("RGBA")
    out = []
    for layer in (off, on):
        layer.putalpha(alpha)
        cell = crop(page_img, box)
        cell.alpha_composite(layer)
        out.append(down(cell, sz, sz))
    return box, out


# The MOD list's DEPTH (kind "hslider"): a groove across the row, a tick at its middle (0), the depth filled blue from
# the middle to the handle (left: negative), the handle an orange bar. HSLIDER_FRAMES is odd, so a frame is at 0.
HSLIDER_FRAMES = 129
HSLIDER_PAD = 14


def hslider_frames(page_img, c):
    x, y, w, h = c["x"], c["y"], c["w"], c["h"]
    box = (x, y, w, h)
    base = crop(page_img, box).convert("RGBA")
    x0, x1, cy = HSLIDER_PAD, w - HSLIDER_PAD, h / 2
    gh, hw, hh = 12, 16, h - 16
    frames = []
    for i in range(HSLIDER_FRAMES):
        v = i / float(HSLIDER_FRAMES - 1)
        cell = base.copy()
        d = ImageDraw.Draw(cell)
        d.rounded_rectangle((x0 * SS, (cy - gh / 2) * SS, x1 * SS, (cy + gh / 2) * SS), radius=gh / 2 * SS,
                            fill=LCD_FILL, outline=(0x0a, 0x0a, 0x0a), width=SS)
        mid, hx = (x0 + x1) / 2, x0 + (x1 - x0) * v
        if abs(hx - mid) > 0.5:
            a, b = sorted((mid, hx))
            d.rectangle((a * SS, (cy - gh / 2 + 2) * SS, b * SS, (cy + gh / 2 - 2) * SS), fill=panel.MOD_BLUE)
        d.rectangle(((mid - 1.5) * SS, (cy - gh / 2 - 7) * SS, (mid + 1.5) * SS, (cy + gh / 2 + 7) * SS), fill=INK_DIM)
        hx = min(max(hx, x0 + hw / 2), x1 - hw / 2)
        d.rounded_rectangle(((hx - hw / 2) * SS, (cy - hh / 2) * SS, (hx + hw / 2) * SS, (cy + hh / 2) * SS),
                            radius=3 * SS, fill=ORANGE, outline=(0x11, 0x11, 0x11), width=2 * SS)
        d.rectangle(((hx - 1) * SS, (cy - hh / 2 + 6) * SS, (hx + 1) * SS, (cy + hh / 2 - 6) * SS), fill=(0x11, 0x11, 0x11))
        frames.append(down(cell, w, h))
    return box, frames


def select_images(w, h):
    """a radio button over a list row's cell (look="select"): off nothing, on an orange frame with a faint tint"""
    off = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    big = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    ImageDraw.Draw(big).rounded_rectangle((SS, SS, w * SS - SS - 1, h * SS - SS - 1), radius=5 * SS,
                                          fill=ORANGE + (40,), outline=ORANGE + (255,), width=4 * SS)
    return off, big.resize((w, h), Image.LANCZOS)


def field_image(w, h):
    """an option field's box with its arrow (drawn into the page for a field always shown; a part of the field's own
    definition for one shown only sometimes: field="row")"""
    img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), radius=4 * SS, fill=LCD_FILL, outline=(0x5a, 0x5a, 0x5a),
                        width=2 * SS)
    mx, my = w - 20, h / 2
    d.polygon([((mx - 7) * SS, (my - 4) * SS), ((mx + 7) * SS, (my - 4) * SS), (mx * SS, (my + 5) * SS)], fill=ORANGE)
    return img.resize((w, h), Image.LANCZOS)


def button_image(w, h, s, fs, fill, ink, radius=3):
    img = Image.new("RGBA", (w * SS, h * SS), BG + (255,))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), radius=radius * SS, fill=fill)
    lines = s.split("\n")
    lh = fs * 1.15
    for i, ln in enumerate(lines):
        y = h / 2 + (i - (len(lines) - 1) / 2) * lh
        d.text((w / 2 * SS, y * SS), ln, font=font(fs * SS), fill=ink, anchor="mm")
    return down(img, w, h)


STYLES = {"dark": (SEG_OFF, INK_DIM, (0x3a, 0x3a, 0x3a), INK), "orange": (ORANGE, (17, 17, 17), (255, 196, 120), (17, 17, 17)),
          "red": ((210, 58, 42), INK, (240, 96, 80), INK)}


def wave_strips(cw, h, levels):
    """the live waveform's two filmstrips (JV-880's envelope columns, filled to the zero line instead of the bottom).
    Each column shows one frame of each, stacked: the top strip at the column's highest level, then over it the bottom
    strip at its lowest. 1 px per level, row 0 at the top, the middle level is zero.
      top (opaque)   frame t: bright from row t down to the bottom; above it the LCD's black, except dim between the
                     zero line and t when t is below zero (the area between the curve and zero)
      bottom (alpha) frame b: clear from the top down to row b; below it opaque: dim down to the zero line when b is
                     above zero, the LCD's black under that
    so what stays bright is the curve inside the column (from its lowest to its highest level), dim between it and zero."""
    assert h == levels, "the waveform is one level per px"
    mid = (levels - 1) // 2
    z = h - 1 - mid                                   # the zero line's row
    bg = LCD_FILL + (255,)

    def at(y, colour):
        return colour if colour != bg or y != z else WAVE_ZERO + (255,)

    top = Image.new("RGBA", (cw, h * levels), bg)
    bot = Image.new("RGBA", (cw, h * levels), (0, 0, 0, 0))
    dt, db = ImageDraw.Draw(top), ImageDraw.Draw(bot)
    for k in range(levels):
        y0, r = k * h, h - 1 - k                      # frame k: the level's row r
        for y in range(h):
            if y >= r:
                ct = WAVE_TIP + (255,)
            else:
                ct = WAVE_FILL + (255,) if (k < mid and y >= z) else bg
            dt.line((0, y0 + y, cw - 1, y0 + y), fill=at(y, ct))
            if y > r:
                cb = WAVE_FILL + (255,) if (k > mid and y <= z) else bg
                db.line((0, y0 + y, cw - 1, y0 + y), fill=at(y, cb))
    return top.convert("RGB"), bot


# ------------------------------------------------------------------------------------------------ label strips
def osc_labels():
    """per oscillator type (option index), the names of its seven parameters (Surge's own; "" where unused)"""
    out = []
    for t in panel.FACTS["osc_types"]:
        out.append([p["name"] if p["ct"] else "" for p in t["params"]])
    return out


def fx_labels():
    """per fx_type option (Surge type, SurgeXXL's order), the names of its twelve parameters"""
    by_type = {t["type"]: t for t in panel.FACTS["fx_types"]}
    import gen_params
    out = []
    for surge_type, _ in gen_params.FX_TYPES:
        t = by_type[surge_type]
        names = [p["name"] if p["ct"] else "" for p in t["params"]]
        if surge_type == 14:   # Airwindows: Surge names the parameters after the chosen effect, live; here by number
            names = ["Effect"] + ["Param %d" % i for i in range(1, len(names))]
        out.append(names)
    return out


ABBREV = [("Unison ", "Uni "), ("Horizontal", "H"), ("Vertical", "V"), ("Frequency", "Freq"), ("Feedback", "Fdbk")]


def short(name, max_px, size):
    f = font(size)
    for a, b in ABBREV:
        if f.getlength(name) > max_px:
            name = name.replace(a, b)
    while f.getlength(name) > max_px and len(name) > 3:
        name = name[:-1]
    return name


def wrap(name, maxw, size, lines=1):
    """a name in at most `lines` lines of at most maxw px: abbreviated (ABBREV), then broken between words, then cut"""
    f = font(size)
    for a, b in ABBREV:
        if f.getlength(name) > maxw * (lines if lines > 1 else 1):
            name = name.replace(a, b)
    if lines <= 1 or f.getlength(name) <= maxw:
        return [name if f.getlength(name) <= maxw / SQUEEZE else short(name, maxw / SQUEEZE, size)]
    words, out = name.split(), [""]
    for wd in words:
        trial = (out[-1] + " " + wd).strip()
        if f.getlength(trial) <= maxw or not out[-1]:
            out[-1] = trial
        elif len(out) < lines:
            out.append(wd)
        else:
            out[-1] = trial
    for a, b in ABBREV:                         # a word still too wide on its own line
        out = [ln.replace(a.strip(), b.strip()) if f.getlength(ln) > maxw else ln for ln in out]
    return [ln if f.getlength(ln) <= maxw / SQUEEZE else short(ln, maxw / SQUEEZE, size) for ln in out]


def strip_h(c):
    """the height of a control's per-type name strip: llines lines of lfs px"""
    lines, lfs = c.get("llines", 1), c.get("lfs", 16)
    return 22 if (lines, lfs) == (1, 16) else int(round(lines * lfs * 1.04 + 6))


def label_strip(page_img, rect, items, size, lines=1):
    """an opaque strip of the page (rect) with each (cx, text) lettered on it, in up to `lines` lines"""
    x, y, w, h = rect
    cell = crop(page_img, rect)
    d = ImageDraw.Draw(cell)
    lh = size * 1.04
    for cx, s, maxw in items:
        lns = [ln for ln in wrap(s, maxw, size, lines) if ln]
        for j, ln in enumerate(lns):
            ly = h / 2 + (j - (len(lns) - 1) / 2) * lh
            log_text("type label", ln, size, "center", cx, y + ly, [cx - maxw / 2, y, maxw, h],
                     squeeze=min(1.0, maxw / max(1.0, font(size).getlength(ln))))
            squeezed_text(cell, (cx - x) * SS, ly * SS, ln, font(size * SS), INK, maxw * SS)
    return down(cell, w, h)


def squeezed_text(img, cx, cy, s, f, colour, maxw):
    """s centred at (cx, cy) on img, narrowed (to no less than SQUEEZE of its width) when wider than maxw"""
    tw = f.getlength(s)
    if tw <= maxw:
        ImageDraw.Draw(img).text((cx, cy), s, font=f, fill=colour, anchor="mm")
        return
    asc, desc = f.getmetrics()
    layer = Image.new("RGBA", (int(tw) + 4, asc + desc + 4), (0, 0, 0, 0))
    ImageDraw.Draw(layer).text((2, 2), s, font=f, fill=colour)
    nw = max(1, int(round(layer.size[0] * max(SQUEEZE, maxw / tw))))
    layer = layer.resize((nw, layer.size[1]), Image.LANCZOS)
    # the text's middle line where anchor "mm" puts it: half the cap height above the baseline
    b = f.getbbox("H")
    img.alpha_composite(layer, (int(cx - nw / 2), int(cy - (2 + asc - (b[3] - b[1]) / 2))))


# ------------------------------------------------------------------------------------------------ TUI.json
def defs_list(tui):
    return tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]


def child_param(child):
    for m in child.get("handle remapping", {}).get("map", []):
        if m.get("key") == "Data" and str(m.get("value", "")).startswith("Parameter "):
            return int(m["value"].split()[1])
    return None


def bstr(x, y, w, h):
    return "%d %d %d %d" % (int(round(x)), int(round(y)), int(round(w)), int(round(h)))


def sub_bounds(comp, x, y, w, h):
    comp["bounds"]["bounds"] = bstr(x, y, w, h)


# The data wheel: a tap gives a control MPC's focus, which the data wheel then turns (and a push of the wheel opens MPC's
# value overlay, or an option field's list). Only the knobs, sliders, faders and option fields take it, and show it: an
# orange ring around the control's own art (the framework's ring is transparent, as it spanned the whole slot, NOTES).
# Buttons, the MOD triangle and pick mode's bar never take it, so a tap on CLEAR or DONE leaves the wheel on DEPTH, and
# a wheel turn never fires a button or picks a source (seen on a Force, 2026-12-02: a push after a triangle tap opened
# the list again, which the wheel could not step through).
# The ring is the definition's first subcomponent, under the control: while shown, one on top took every touch, so a
# focused knob or slider could not be dragged again (a Force, 2026-12-03). A film control's art is opaque (cut from the
# page), so its ring is FOCUS_MARGIN px bigger than the art all round and shows outside it; an option field's picture
# is in the page's background, so its ring is the field's box.
FOCUS_RING = "ff%02x%02x%02x" % ORANGE
FOCUS_THICK = 3.0
FOCUS_MARGIN = 4


def focus_ring(comp, x, y, w, h):
    """a definition's Focus subcomponent as the visible ring, at (x, y, w, h) in the definition"""
    d = comp["componentData"]["data"]
    d["backgroundColour"], d["outlineColour"], d["outlineThickness"] = "00000000", FOCUS_RING, FOCUS_THICK
    sub_bounds(comp, x, y, w, h)


def label_comp(name, x, y, w, h, colour, size, just="horizontallyCentred verticallyCentred"):
    return {"version": 2, "componentData": {"version": 1, "name": name, "type": "Label", "data": {
        "version": 1, "textStyle": {"version": 1, "font": {"version": 1, "name": "Titillium Web", "style": "SemiBold",
                                                          "height": float(size)},
                                    "colour": colour, "justification": just, "case": "Original"},
        "type": "Value", "handleName": "Data"}},
        "handle remapping": {"version": 1, "map": []},
        "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": "Always",
                   "boundsType": "Absolute", "bounds": bstr(x, y, w, h), "additionalInvalidatingHandles": []}}


def image_comp(img, x, y, w, h, handles=None):
    return {"version": 2, "componentData": {"version": 1, "name": "Picture", "type": "Image", "data": {
        "version": 2, "imageType": "Regular", "colour": "0", "image": img}},
        "handle remapping": {"version": 1, "map": []},
        "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": "Always",
                   "boundsType": "Absolute", "bounds": bstr(x, y, w, h),
                   "additionalInvalidatingHandles": handles or []}}


class Skin:
    def __init__(self, skin):
        self.skin = skin
        self.tui = json.load(open(os.path.join(skin, "TUI.json")))
        self.defs = {d["key"]: d for d in defs_list(self.tui)}
        self.order = [p["key"] for p in panel.PARAMS]
        self.index = {k: i for i, k in enumerate(self.order)}
        self.new_defs = []
        self.written = set()
        self.wheel = set()          # the definitions that take the data wheel (build_page)
        self.vp_done = {}           # the pop-over's controls made so far (the same on every page): their placements

    def save(self, img, name):
        img.save(os.path.join(self.skin, name), optimize=True)
        self.written.add(name)
        return name

    def tabs_of(self, t):
        """the sub-page components of page t (one per Q-Link page)"""
        out = []
        for tab in self.tui["pageData"]["tabs"]:
            if tab["componentName"].split("|")[0] == panel.TABS[t]:
                out.append(self.defs[tab["componentName"]])
        return out

    def add_def(self, key, comps, actions_from):
        d = copy.deepcopy(actions_from)
        d["key"] = key
        d["value"]["componentsData"] = comps
        self.new_defs.append(d)
        self.defs[key] = d
        return d


def find_sub(defn, ctype, name=None):
    for comp in defn["value"]["componentsData"]:
        cd = comp["componentData"]
        if cd["type"] == ctype and (name is None or cd["name"] == name):
            return comp
    return None


# ------------------------------------------------------------------------------------------------ pick mode
# Modulation from a page (panel.mod_corner, src/engine.cpp Pick mode): the MOD triangle (the page's source list popup's field,
# drawn into the page), its source list laid out anew (MOD_LIST: bigger cells under group headings; option 0, no
# source, has none) with a mark on each cell (msrc_<n>: a blue ring when the source has routings on other pages, a blue
# dot when on this one, a green outline on pick mode's source: a copy of the cell's button with the mark drawn in), the bar shown in pick mode, and on every modulation
# target of the page a mark (mm_<key>: a dot when something modulates it, green when the picked source does, a green
# frame round the selected routing's control, a veil when it can't) and a tap plate (a button of mod_pick's radio
# group).
MOD_GREEN = (0x5c, 0xe0, 0x6a)


def mod_list_rects():
    """(panel rect, [option rects], [(heading rect, title)]) of the source list, page px"""
    L = panel.MOD_LIST
    rows = max(n for _, n in panel.MOD_LIST_GROUPS)
    cols = len(panel.MOD_LIST_GROUPS)
    pw = 2 * L["pad"] + cols * L["cw"] + (cols - 1) * L["gap"]
    ph = 2 * L["pad"] + L["head"] + L["vgap"] + rows * (L["rh"] + L["vgap"]) - L["vgap"]
    opts, heads = [], []
    for col, (title, n) in enumerate(panel.MOD_LIST_GROUPS):
        x = L["x"] + L["pad"] + col * (L["cw"] + L["gap"])
        heads.append(((x, L["y"] + L["pad"], L["cw"], L["head"]), title))
        for r in range(n):
            opts.append((x, L["y"] + L["pad"] + L["head"] + L["vgap"] + r * (L["rh"] + L["vgap"]), L["cw"], L["rh"]))
    assert len(opts) == len(panel.P["mod_pick_src"]["options"]) - 2     # option 0 (no source), the last (Rest): no cell
    assert L["y"] + ph <= panel.H and L["x"] + pw <= panel.W
    return (L["x"], L["y"], pw, ph), opts, heads


def draw_mod_triangle(d, c):
    """the MOD triangle: an orange right triangle in the box's top right corner with a small dark wave in it"""
    x, y, w, h = c["x"], c["y"], c["w"], c["h"]
    d.polygon([((x + 2) * SS, (y + 2) * SS), ((x + w - 2) * SS, (y + 2) * SS), ((x + w - 2) * SS, (y + h - 2) * SS)],
              fill=ORANGE)
    cx, cy, a = x + w * 0.66, y + h * 0.30, 7.0
    pts = [((cx - 11 + i) * SS, (cy - a * math.sin(i / 22 * 2 * math.pi)) * SS) for i in range(23)]
    d.line(pts, fill=(17, 17, 17), width=3 * SS)


def draw_mod_bar(img, c):
    d = ImageDraw.Draw(img)
    rows = c.get("rows") or [(c["x"], c["y"], c["w"], c["h"])]
    for x, y, w, h in rows:                          # each row filled, then the outline round them all
        d.rectangle((x * SS, y * SS, (x + w) * SS - 1, (y + h) * SS - 1), fill=BG)
    pts = [(rows[0][0], rows[0][1])]
    for x, y, w, h in rows:
        pts += [(x + w, y), (x + w, y + h)]
    pts.append((rows[-1][0], rows[-1][1] + rows[-1][3]))
    pts = [(px * SS + (-1 if px > rows[0][0] else 1) * SS, py * SS + (-1 if py > rows[0][1] else 1) * SS)
           for px, py in pts]
    d.line(pts + pts[:1], fill=panel.MOD_BLUE, width=3 * SS, joint="curve")
    if c.get("rule"):
        rx, ry, rw = c["rule"]
        d.rectangle((rx * SS, ry * SS, (rx + rw) * SS, (ry + 1) * SS), fill=(0x3a, 0x3a, 0x3a))
    for tx, ty, tw, ts, size, colour, align in c["texts"]:
        text_at(d, tx, ty, tw, ts, size, colour, align)


DIM_FILL, DIM_INK = (0x2a, 0x2a, 0x2a), (0x6a, 0x6a, 0x6a)


def draw_mod_dims(img, c):
    """the bar's controls that are shown only sometimes, dimmed, under where they appear: a grey knob, grey buttons"""
    d = ImageDraw.Draw(img)
    for dim in c.get("dims", []):
        if dim[0] == "knob":
            _, cx, cy, ks = dim
            cell = Image.new("RGBA", (ks * SS, ks * SS), (0, 0, 0, 0))
            for layer in [svg(art("valley", p), ks * SS, ks * SS) for p in KNOB]:
                paste(cell, layer, 0, 0)
            grey = cell.convert("LA").convert("RGBA")
            grey.putalpha(grey.getchannel("A").point(lambda a: a * 30 // 100))
            paste(img, grey, (cx - ks / 2) * SS, (cy - ks / 2) * SS)
        else:
            _, bx, by, bw, bh, label = dim
            d.rounded_rectangle((bx * SS, by * SS, (bx + bw) * SS - 1, (by + bh) * SS - 1), radius=3 * SS,
                                fill=DIM_FILL)
            d.text(((bx + bw / 2) * SS, (by + bh / 2) * SS), label, font=font(24 * SS), fill=DIM_INK, anchor="mm")
            log_text("button", label, 24, "center", bx + bw / 2, by + bh / 2, [bx, by, bw, bh])


def plate_images(w, h):
    """a tap plate: a blue tint with a blue rim; lit (the tap's flash) a bright fill"""
    out = []
    for fill, rim in (((0x4a, 0xa8, 0xff, 46), panel.MOD_BLUE + (235,)), ((0xc8, 0xe6, 0xff, 170), (255, 255, 255, 255))):
        img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
        ImageDraw.Draw(img).rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), radius=6 * SS, fill=fill, outline=rim,
                                              width=3 * SS)
        out.append(img.resize((w, h), Image.LANCZOS))
    return out


MARK_DOT = 22


SEL_OUT = 7     # the selected routing's frame: this far outside the control's box (round the plate's rim)


def mark_images(w, h):
    """per mark state 1..4: (image, x, y) relative to the control's box: a blue dot (modulated), a bigger green dot with
    a white ring (modulated by the picked source), a dark veil over the whole box (the picked source can't modulate it),
    the green dot with a green frame round the box (the selected routing: DEPTH and CLEAR act on it)"""
    def dot(fill, ring, size):
        img = Image.new("RGBA", (size * SS, size * SS), (0, 0, 0, 0))
        ImageDraw.Draw(img).ellipse((0, 0, size * SS - 1, size * SS - 1), fill=fill + (255,), outline=ring,
                                    width=3 * SS)
        return img.resize((size, size), Image.LANCZOS)
    out = []
    for fill, ring, size in ((panel.MOD_BLUE, (17, 17, 17), MARK_DOT), (MOD_GREEN, (255, 255, 255), MARK_DOT + 6)):
        out.append((dot(fill, ring, size), w - size, 0))
    out.append((cant_veil(w, h), 0, 0))
    o = SEL_OUT
    fw, fh = w + 2 * o, h + 2 * o
    big = Image.new("RGBA", (fw * SS, fh * SS), (0, 0, 0, 0))
    ImageDraw.Draw(big).rounded_rectangle((SS, SS, (fw - 1) * SS - 1, (fh - 1) * SS - 1), radius=9 * SS,
                                          outline=MOD_GREEN + (255,), width=5 * SS)
    sel = big.resize((fw, fh), Image.LANCZOS)
    g = dot(MOD_GREEN, (255, 255, 255), MARK_DOT + 6)
    sel.alpha_composite(g, (fw - o - g.size[0], o))
    out.append((sel, -o, -o))
    return out


def cant_veil(w, h):
    """over a control the picked source can't modulate, and over its plate: nearly black, grey hatching, a grey rim, so
    it doesn't read as a plate (and takes the tap: nothing happens)"""
    img = Image.new("RGBA", (w * SS, h * SS), (0x12, 0x12, 0x12, 215))
    d = ImageDraw.Draw(img)
    step = 18 * SS
    for k in range(-h * SS, w * SS, step):
        d.line((k, h * SS, k + h * SS, 0), fill=(0x60, 0x60, 0x60, 150), width=2 * SS)
    d.rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), radius=6 * SS, outline=(0x6a, 0x6a, 0x6a, 255), width=2 * SS)
    return img.resize((w, h), Image.LANCZOS)


def src_mark_images(cw, ch):
    """the source list's cell marks, per msrc state 1..5, cell-sized: a blue ring (routings on other pages only), a blue
    dot (one on this page), and the same with a green outline (pick mode's source)"""
    size = 18
    out = []
    for pick in (False, True):
        for kind in (None, "ring", "dot") if pick else ("ring", "dot"):
            img = Image.new("RGBA", (cw * SS, ch * SS), (0, 0, 0, 0))
            d = ImageDraw.Draw(img)
            if pick:
                d.rounded_rectangle((0, 0, cw * SS - 1, ch * SS - 1), radius=4 * SS, outline=MOD_GREEN + (255,),
                                    width=4 * SS)
            x0, y0 = (cw - size - 5) * SS, 5 * SS
            box = (x0, y0, x0 + size * SS - 1, y0 + size * SS - 1)
            if kind == "ring":
                d.ellipse(box, outline=panel.MOD_BLUE + (255,), width=4 * SS)
            elif kind == "dot":
                d.ellipse(box, fill=panel.MOD_BLUE + (255,), outline=(17, 17, 17, 255), width=2 * SS)
            out.append(img.resize((cw, ch), Image.LANCZOS))
    return out


def shown_when(handles, comp):
    comp["bounds"]["showWhenDataModelInvalid"] = "Show"
    comp["bounds"]["additionalInvalidatingHandles"] = handles
    return comp


def placed_comp(dk, name, x, y, w, h, data=None, handles=None):
    m = [] if data is None else [{"key": "Data", "value": "Parameter %d" % data}]
    return {"version": 2, "componentData": {"version": 1, "name": name, "type": dk,
                                            "data": {"version": 1, "handleName": "Data"}},
            "handle remapping": {"version": 1, "map": m},
            "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show",
                       "whenVisible": "Always", "boundsType": "Absolute", "bounds": bstr(x, y, w, h),
                       "additionalInvalidatingHandles": handles or []}}


def picture_def(sk, dk, img_name, w, h, touch):
    """a local definition showing one image; touch=False lets a touch through to what is under it"""
    tmpl = next(dd for k2, dd in sk.defs.items() if k2.startswith("shReadout"))
    d = sk.add_def(dk, [image_comp(img_name, 0, 0, w, h)], tmpl)
    d["value"]["actions"] = []
    d["value"]["ignoreMousePresses"] = not touch
    return d


def mod_parts(sk, t, cs, page_bar):
    """components for page t: (marks: over the controls, always; plates and veils (can't): in pick mode; bar: pick
    mode's; ask: the panel over the bar's controls while CL.ALL asks; src_cells: the open source list's marked cells)"""
    import gen_params
    mode = "IndexedEnabling/1/2/Parameter %d" % sk.index["mod_mode"]
    targets = gen_params.MOD_TARGETS
    nopts = len(panel.P["mod_pick"]["options"])       # (the parameter's own count: check_groups)
    seg = next(dd for k2, dd in sk.defs.items() if k2.startswith("shSeg_"))
    marks, plates, veils, src_cells = [], [], [], []
    nstates = len(gen_params.MARK_STATES)
    for c in cs:
        if c["key"] not in targets or c.get("when"):
            continue
        x, y, w, h = panel.touch_box(c)
        mk = "mm_" + c["key"]
        for state, (img, ox, oy) in enumerate(mark_images(w, h), 1):
            dk = "sx_%d_%s_%d" % (t, mk, state)
            cant = gen_params.MARK_STATES[state] == "Can't"     # over the plate, taking its tap
            picture_def(sk, dk, sk.save(img, dk + ".png"), img.size[0], img.size[1], touch=cant)
            (veils if cant else marks).append(
                placed_comp(dk, "%s mark %d" % (c["key"], state), x + ox, y + oy, img.size[0], img.size[1],
                            handles=["IndexedEnabling/%d/%d/Parameter %d" % (state, nstates, sk.index[mk])]))
        off, on = plate_images(w, h)
        dk = "sx_%d_plate_%s" % (t, c["key"])
        comps = copy.deepcopy(seg["value"]["componentsData"])
        b = comps[0]["componentData"]["data"]
        b["offImage"] = sk.save(off, "sx_%d_plate_%dx%d_off.png" % (t, w, h))
        b["onImage"] = sk.save(on, "sx_%d_plate_%dx%d_on.png" % (t, w, h))
        b["buttonId"], b["numButtonsInGroup"] = targets.index(c["key"]) + 1, nopts
        sub_bounds(comps[0], 0, 0, w, h)
        sk.add_def(dk, comps, seg)
        plates.append(placed_comp(dk, "%s plate" % c["key"], x, y, w, h, data=sk.index["mod_pick"], handles=[mode]))
    bc = next(c for c in cs if c["kind"] == "modbar")
    x, y, w, h = bc["x"], bc["y"], bc["w"], bc["h"]
    bar_img = page_bar.copy()
    draw_mod_dims(bar_img, bc)
    bar = []
    for r, (x, y, w, h) in enumerate(bc.get("rows") or [(x, y, w, h)]):   # a picture per row: touches go nowhere else
        dk = "sx_%d_modbar_%d" % (t, r)
        picture_def(sk, dk, sk.save(down(crop(bar_img, (x, y, w, h)), w, h), dk + ".png"), w, h, touch=True)
        bar.append(placed_comp(dk, "Pick mode bar %d" % (r + 1), x, y, w, h, handles=[mode]))
    ax, ay, aw, ah = bc["ask"]
    dk = "sx_%d_modask" % t
    ask_img = page_bar.copy()                         # the bar's own lettering under it (DEPTH) cleared too
    ImageDraw.Draw(ask_img).rectangle((ax * SS, (ay + 1) * SS, (ax + aw) * SS - 1, (ay + ah - 1) * SS - 1), fill=BG)
    picture_def(sk, dk, sk.save(down(crop(ask_img, (ax, ay, aw, ah)), aw, ah), dk + ".png"), aw, ah, touch=True)
    ask = [placed_comp(dk, "Pick mode question", ax, ay, aw, ah,
                       handles=["IndexedEnabling/1/2/Parameter %d" % sk.index["mod_ask"]])]
    return marks, plates, veils, bar, ask, list_cells(sk, t)


def list_cells(sk, t):
    """the open source list's marked cells, over its own (the engine has the marks Off while no list is open): each a
    button of the list's radio group, the cell with its mark drawn in, so a tap on it picks the source (a picture over
    the cell would take the tap: seen on a Force, 2026-12-02)"""
    import gen_params
    seg = next(dd for k2, dd in sk.defs.items() if k2.startswith("shSeg_"))
    src_cells = []
    _, rects, _ = mod_list_rects()
    cw, ch = rects[0][2], rects[0][3]
    opts = panel.P["mod_pick_src"]["options"]
    nsrc = len(gen_params.SRC_MARK_STATES)
    lk = gen_params.mod_list_key(t)
    fs = popup_px(sk, "%d_%s" % (t, lk), str(t), lk, cw, ch)
    marks_img = src_mark_images(cw, ch)
    for n, (rx, ry, _, _) in enumerate(rects, 1):
        cell = button_image(cw, ch, opts[n], fs, SEG_OFF, INK_DIM).convert("RGBA")
        for state, mark in enumerate(marks_img, 1):
            img = cell.copy()
            img.alpha_composite(mark)
            dk = "sx_%d_msrc_%d_%d" % (t, n, state)
            comps = copy.deepcopy(seg["value"]["componentsData"])
            b = comps[0]["componentData"]["data"]
            b["offImage"] = b["onImage"] = sk.save(img, dk + ".png")
            b["buttonId"], b["numButtonsInGroup"] = n, len(opts)
            sub_bounds(comps[0], 0, 0, cw, ch)
            sk.add_def(dk, comps, seg)
            src_cells.append(placed_comp(dk, "source %d mark %d" % (n, state), rx, ry, cw, ch,
                                         data=sk.index[lk],
                                         handles=["IndexedEnabling/%d/%d/Parameter %d" %
                                                  (state, nsrc, sk.index["msrc_%d" % n])]))
    return src_cells


# ------------------------------------------------------------------------------------------------ main
# ---------------------------------------------------------------------------------------------- value pop-overs
# MPC draws a live text in a JUCE Label: the box less a 5 px border each side; text too wide is narrowed, down to
# MIN_HSCALE of its width, and if that is not enough, cut: glyphs come off the end until the rest (narrowed) plus three
# full-width dots fit ("Inharmo..."). tools/skin_preview.py draws it so; the engine (src/value_fit.inc) knows what is cut.
LABEL_BORDER = 5
MIN_HSCALE = 0.7            # JUCE's Font::getDefaultMinimumHorizontalScaleFactor()
FONT_DIV = 1.52             # MPC draws a font height h at h / 1.52 px (mpc-vst-plugins docs/COMMUNITY_SKINS.md)
POP_FILL, POP_EDGE = (0x12, 0x12, 0x12), ORANGE


def mpc_fit(s, f, avail):
    """what MPC draws of s in avail px (one line): (prefix, x scale, ellipsis). Text that fits is drawn as is; text that
    fits when narrowed to no less than MIN_HSCALE is narrowed just enough; anything longer is narrowed to MIN_HSCALE and
    cut (JUCE's fitLineIntoSpace / insertEllipsis): glyphs come off the end until the rest plus three full-width dots
    fit, the dots starting where the last glyph removed started (so a space before it stays: "Same as ...")"""
    w = f.getlength(s)
    if w <= avail:
        return s, 1.0, False
    if w * MIN_HSCALE < avail:
        return s, avail / w, False
    dots = 3 * f.getlength(".")
    k = len(s) - 1
    while k > 0 and MIN_HSCALE * f.getlength(s[:k]) + dots > avail:
        k -= 1
    return s[:k], MIN_HSCALE, True


POP_TARGETS = {}    # key -> (room px, font px): what the engine needs to know (src/value_fit.inc)


def pop_overs(sk, t, c, cs, vrects):
    """a "pop" control: one pop-over per target control, shown while c["key"] is at its number in
    gen_params.POP_KEYS; notes each target's room and font for src/value_fit.inc"""
    import gen_params
    w = c["w"]
    tmpl = next(dd for k2, dd in sk.defs.items() if k2.startswith("shReadout"))
    by = {o["key"]: o for o in cs}
    n, pidx = len(gen_params.POP_KEYS) + 1, sk.index[c["key"]]
    comps = []
    for key in c["keys"]:
        o = by[key]
        vx, vy, vw, vh = vrects[key]
        h, size = int(round(vh)) + 12, o.get("value_size", 17)
        dk = "sx_%d_%s_%dx%d_%d" % (t, c["key"], w, h, int(size))
        if dk not in sk.defs:
            img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
            ImageDraw.Draw(img).rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), radius=5 * SS, fill=POP_FILL + (255,),
                                                  outline=POP_EDGE, width=2 * SS)
            bg = sk.save(down(img, w, h), "%s.png" % dk)
            d = sk.add_def(dk, [image_comp(bg, 0, 0, w, h),
                                label_comp("Value", 0, 0, w, h, o.get("value_colour", VALUE_COLOUR), size)], tmpl)
            d["value"]["actions"] = []                 # shows a value: a touch does nothing with it
            d["value"]["ignoreMousePresses"] = True
        if "x0" in c:
            x0, x1 = c["x0"], c["x1"]
        else:   # the frame it is in
            fr = next(f for f in panel.ART[t] if f[0] == "frame" and f[1] <= vx + vw / 2 <= f[1] + f[3]
                      and f[2] <= vy <= f[2] + f[4])
            x0, x1 = fr[1] + 8, fr[1] + fr[3] - 8
        x = min(max(vx + vw / 2 - w / 2, x0), x1 - w)
        comps.append({"version": 2, "componentData": {"version": 1, "name": "%s pop-over" % key, "type": dk,
                                                      "data": {"version": 1, "handleName": "Data"}},
                      "handle remapping": {"version": 1, "map": [
                          {"key": "Data", "value": "Parameter %d" % sk.index[key]}]},
                      "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show",
                                 "whenVisible": "Always", "boundsType": "Absolute",
                                 "bounds": bstr(x, vy + vh / 2 - h / 2, w, h),
                                 "additionalInvalidatingHandles": [
                                     "IndexedEnabling/%d/%d/Parameter %d" % (gen_params.POP_KEYS.index(key) + 1, n,
                                                                             pidx)]}})
        POP_TARGETS[key] = (vw - 2 * LABEL_BORDER, int(round(size / FONT_DIV)))
    return comps


def write_fit_table():
    """src/value_fit.inc: what the engine needs to tell whether MPC cuts a value text (Titillium's advances at each
    value font's px, each box's room), in 1/64 px, for every key of gen_params.POP_KEYS"""
    import gen_params
    missing = [k for k in gen_params.POP_KEYS if k not in POP_TARGETS]
    assert not missing, "POP_KEYS without a pop-over: %s" % missing
    pxs = sorted({px for _, px in POP_TARGETS.values()})
    lines = ["// GENERATED by tools/panel_art.py -- do not edit. Whether MPC cuts a value text in its box (a JUCE Label:",
             "// text too wide is narrowed to kFitMinScale, then cut with \"...\"), for the value pop-overs: Titillium",
             "// Web SemiBold's advance per character ' '..'~' at each value font's px, any other character (a UTF-8",
             "// sequence counts once) as the widest, and each pop-over target's room (its box less the Label's border)",
             "// and font, in gen_params.POP_KEYS' order (value_pop n is target n - 1). In 1/64 px.",
             "static const float kFitMinScale = %.2ff;" % MIN_HSCALE,
             "static const int kFitAdv[%d][96] = {   // the last: any other character" % len(pxs)]
    for px in pxs:
        f = ImageFont.truetype(LIVE_FONT, px)
        adv = [int(round(f.getlength(chr(ch)) * 64)) for ch in range(32, 127)]
        lines.append("  {%s},   // %d px" % (", ".join(str(a) for a in adv + [max(adv)]), px))
    lines += ["};", "struct FitTarget {", "  int param, font, room;", "};", "static const FitTarget kFitTargets[] = {"]
    for key in gen_params.POP_KEYS:
        room, px = POP_TARGETS[key]
        lines.append("  {P_%s, %d, %d},   // %g px at %d px" % (key.upper(), pxs.index(px), int(round(room * 64)), room, px))
    lines += ["};", ""]
    text = "\n".join(lines)
    path = os.path.join(ROOT, "src", "value_fit.inc")
    if not os.path.exists(path) or open(path).read() != text:     # unchanged: ninja doesn't rebuild the engine
        with open(path, "w") as fh:
            fh.write(text)


# ------------------------------------------------------------------------------------------------ VOICE / PATCH
# The pop-over (panel.vp_corner): its triangle, drawn into every page and into the pop-over's pictures (the triangle's
# clear button is over everything), and its two pictures, one per sub-page, the whole plugin area each: the header and
# the macro strip (the same in both, so a control shown on both sub-pages is cut from either), REVERT dimmed (the button
# covers it while there is something to revert to), then BROWSE's column titles and row bands or VOICE's frames, and the
# names under its knobs. A picture takes the touches its controls don't (the page under it gets none).
def draw_vp_triangle(d, x, y, s):
    """an orange right triangle in the box's top left corner, with three dark lines in it (a list)"""
    d.polygon([((x + 2) * SS, (y + 2) * SS), ((x + s - 2) * SS, (y + 2) * SS), ((x + 2) * SS, (y + s - 2) * SS)],
              fill=ORANGE)
    for i, w in enumerate((22, 16, 10)):
        ly = y + 10 + i * 7
        d.line(((x + 8) * SS, ly * SS, (x + 8 + w) * SS, ly * SS), fill=(17, 17, 17), width=3 * SS)


def vp_pictures(sk):
    """the pop-over's two pictures (SS), drawn, saved and defined once"""
    if getattr(sk, "vp", None):
        return sk.vp
    sk.vp = {}
    page0 = PAGE[0]
    for view in ("browse", "voice", "keys"):
        PAGE[0] = "pop-over " + view
        img = Image.new("RGBA", (panel.W * SS, panel.H * SS), BG + (255,))
        d = ImageDraw.Draw(img)
        items = panel.VP_ART["head"] + panel.VP_ART[view]
        for item in items:
            if item[0] in ("frame", "lcd", "line", "band", "field"):
                draw_art(d, item)
        for item in items:
            if item[0] in ("header", "text", "ink"):
                draw_art(d, item)
        d.rectangle((0, 0, panel.W * SS - 1, panel.H * SS - 1), outline=ORANGE, width=2 * SS)
        draw_vp_triangle(d, 2, 0, panel.VP_TRI)
        rx, ry, rw, rh = panel.VP_REVERT
        dim = button_image(rw, rh, "REVERT", 26, DIM_FILL, DIM_INK).convert("RGBA")
        paste(img, dim.resize((rw * SS, rh * SS), Image.LANCZOS), rx * SS, ry * SS)
        for c in panel.controls(0):
            if c.get("vp") and c.get("view") in (view, None) and c["kind"] == "knob" and c.get("label"):
                text_at(d, c["cx"] - 80, c["cy"] + c["s"] / 2 + 4, 160, c["label"], c["fs"], INK, kind="control name")
        sk.vp[view] = img
        dk = "sx_vp_%s" % view
        picture_def(sk, dk, sk.save(down(img, panel.W, panel.H), dk + ".png"), panel.W, panel.H, touch=True)
    PAGE[0] = page0
    return sk.vp


# ---------------------------------------------------------------------------------------------- the browser's touch
# What layout.conf can't say about BROWSE (panel.vp_corner), the same on every page and made once (vp_pads):
#   under its controls: the selected row's frame per row (pb<x>_sel), the patch rows' source boxes (pbp_kind_<r>: a
#     title's band with the box's top, a member's sides, the last one's bottom), the frame round the column with the
#     data wheel (pb_focus), the search field's placeholder (pb_find_state Empty), the keyboard's SHIFT as it stands
#     (kb_shift; its key's own picture is clear, so this shows through);
#   over them: a pad on each row and title (a film knob with nothing to see, on pb_nav: its touch sets the row's or
#     title's trigger, Tap, and gives it MPC's focus, so the data wheel and a drag move pb_nav; a push of the wheel sets
#     pb_push, Push), and each column's scroll bar (film knobs on pb<x>_bar and pb<x>_bar_end, no focus: its thumb as
#     long as the share of the list shown; dragged, it scrolls);
#   the OPTIONS panel (pb_opts), which takes the touches its two switches (over it) don't.
GROUP_LINE = (0xc9, 0x7a, 0x1c)
GROUP_FILL = (0x3d, 0x2c, 0x16)
BAR_TRACK = (0x3a, 0x3a, 0x3a)


def act(on, handler, handle):
    return {"version": 2, "onAction": on, "handler": handler, "handleName": handle, "additionalData": "",
            "handle remapping": {"version": 1, "map": []}}


def film_def(sk, dk, frames, w, h, actions, focus):
    """a local definition: a film knob of frames (w x h each) and no art of its own; focus: it takes MPC's focus (an
    invisible ring: the column's frame shows where the wheel is)"""
    tmpl = next(dd for k2, dd in sk.defs.items() if k2.startswith("shKnob"))
    film = copy.deepcopy(find_sub(tmpl, "Knob"))
    film["componentData"]["data"].update({"filmStrip": sk.save(strip(frames, alpha=True), dk + ".png"), "numFrames": len(frames),
                                          "dragOrientation": "Vertical"})
    sub_bounds(film, 0, 0, w, h)
    comps = [film]
    if focus:
        ring = copy.deepcopy(find_sub(tmpl, "Focus"))
        ring["componentData"]["data"].update({"backgroundColour": "00000000", "outlineColour": "00000000"})
        sub_bounds(ring, 0, 0, w, h)
        comps.insert(0, ring)
        sk.wheel.add(dk)
    d = sk.add_def(dk, comps, tmpl)
    d["value"]["actions"] = actions
    d["value"]["ignoreMousePresses"] = False
    return d


def bar_frames(w, h):
    """a scroll bar's two filmstrips (gen_params.PB_BAR_FRAMES each, frame 0 nothing: the rows fit): (top: the track,
    the thumb from its top edge (frame n - 1 at the bar's top .. 1 at its bottom) down to the bar's end; end: the track
    again from the thumb's end (frame 1 at the top .. n - 1 at the bottom) down, over the thumb), so the two show a
    thumb as long as the share of the list shown (src/engine.cpp pbBarSync)"""
    n = gen_params.PB_BAR_FRAMES
    q = n - 2
    cx, tw, kw = w / 2, 3, 7                     # the track's and the thumb's half widths

    def frame(paint):
        img = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
        paint(ImageDraw.Draw(img))
        return down_a(img, w, h)

    def track(d, y0):
        d.rounded_rectangle(((cx - tw) * SS, y0 * SS, (cx + tw) * SS, h * SS - 1), radius=3 * SS, fill=BAR_TRACK)

    top, end = [Image.new("RGBA", (w, h), (0, 0, 0, 0))], [Image.new("RGBA", (w, h), (0, 0, 0, 0))]
    for i in range(1, n):
        ya = (n - 1 - i) / q * h
        top.append(frame(lambda d: (track(d, 0), d.rounded_rectangle(((cx - kw) * SS, ya * SS, (cx + kw) * SS,
                                                                       h * SS - 1), radius=5 * SS, fill=ORANGE)
                                    if ya < h - 2 else None)))
        yb = (i - 1) / q * h
        end.append(frame(lambda d: (d.rectangle(((cx - kw - 1) * SS, yb * SS, (cx + kw + 1) * SS, h * SS - 1),
                                                fill=BG + (255,)), track(d, yb)) if yb < h - 1 else None))
    return top, end


def group_images(w, h, pitch):
    """a patch row's part of its source's box: (title: the band and the box's top, member: its sides, last: its sides
    and bottom), the title and member pitch px tall (to the next row), the last h"""
    def draw(height, box, fill):
        img = Image.new("RGBA", (w * SS, height * SS), (0, 0, 0, 0))
        ImageDraw.Draw(img).rounded_rectangle([v * SS for v in box], radius=8 * SS, fill=fill,
                                              outline=GROUP_LINE + (255,), width=2 * SS)
        return down_a(img, w, height)
    title = draw(pitch, (1, 1, w - 1, pitch + 14), GROUP_FILL + (255,))
    member = draw(pitch, (1, -14, w - 1, pitch + 14), None)
    last = draw(h, (1, -14, w - 1, h - 1), None)
    return title, member, last


def kb_shift_images(w, h):
    """SHIFT as kb_shift has it: Off, Shift (the next letter a capital), Caps (every letter)"""
    return [button_image(w, h, "SHIFT", 28, SEG_OFF, INK_DIM),
            button_image(w, h, "SHIFT", 28, (0x5a, 0x37, 0x0c), ORANGE),
            button_image(w, h, "CAPS", 28, ORANGE, (17, 17, 17))]


def opts_image(w, h):
    """the OPTIONS panel: its title and each switch's name (the switches are over it)"""
    big = Image.new("RGBA", (w * SS, h * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    d.rounded_rectangle((0, 0, w * SS - 1, h * SS - 1), radius=6 * SS, fill=(0x24, 0x24, 0x24, 255), outline=ORANGE,
                        width=3 * SS)
    ox, oy = panel.VP_OPTS[:2]
    PAGE[0] = "pop-over options"
    text_at(d, 20, 14, w - 40, "BROWSER OPTIONS", HEADER_PX, INK_DIM, "left", kind="header")
    for i, (_, name) in enumerate(panel.VP_OPTS_ROWS):
        text_at(d, 20, 62 + i * 56 + 6, w - 280, name, 28, INK, "left", kind="control name")
    return down_a(big, w, h)


def vp_pads(sk):
    """(under, over, opts): the browser's components made by panel_art, the same on every page (see above)"""
    if getattr(sk, "vp_parts", None):
        return sk.vp_parts
    nviews = len(gen_params.VP_VIEWS)
    browse_h = "IndexedEnabling/%d/%d/Parameter %d" % (gen_params.VP_VIEWS.index("Browse"), nviews, sk.index["vp_view"])

    def shown(key, state, n):
        return ["IndexedEnabling/%d/%d/Parameter %d" % (state, n, sk.index[key])]

    under, over = [], []
    rows = panel.VP_ROWS
    kinds = len(gen_params.PB_KINDS)
    # the patch rows' boxes, then every row's selection frame
    rx, ry, rw, rh = panel.vp_rows("p")[0]
    for k, img in enumerate(group_images(rw, rh, panel.VP_ROW_P), 1):
        name = sk.save(img, "sx_vp_group_%d.png" % k)
        for r, (x, y, w, h) in enumerate(panel.vp_rows("p")):
            under.append(image_comp(name, x, y, img.size[0], img.size[1], shown("pbp_kind_%d" % (r + 1), k, kinds)))
    for x in gen_params.PB_LISTS:
        for r, (bx, by, bw, bh) in enumerate(panel.vp_rows(x)):
            name = sk.save(select_images(bw, bh)[1], "sx_vp_sel_%dx%d.png" % (bw, bh))
            under.append(image_comp(name, bx, by, bw, bh, shown("pb%s_sel" % x, r + 1, rows + 1)))
    # the frame round the column with the wheel
    nf = len(gen_params.PB_FOCUS)
    for i, x in enumerate(gen_params.PB_LISTS, 1):
        cx0, cw, _ = panel.VP_COLS[x]
        fx, fy, fw, fh = cx0 - 5, panel.VP_HEAD + 2, cw + 10, panel.VP_MACRO_Y - 2 - panel.VP_HEAD - 3
        big = Image.new("RGBA", (fw * SS, fh * SS), (0, 0, 0, 0))
        ImageDraw.Draw(big).rounded_rectangle((SS, SS, fw * SS - SS - 1, fh * SS - SS - 1), radius=7 * SS,
                                              outline=ORANGE, width=3 * SS)
        under.append(image_comp(sk.save(down_a(big, fw, fh), "sx_vp_focus_%s.png" % x), fx, fy, fw, fh,
                                shown("pb_focus", i, nf)))
    # the search field's placeholder
    fx, fy, fw, fh = panel.VP_FIND
    big = Image.new("RGBA", ((fw - 44) * SS, fh * SS), (0, 0, 0, 0))
    PAGE[0] = "pop-over browse"
    text_at(ImageDraw.Draw(big), 6, fh / 2 - 26 * 0.65, fw - 60, "SEARCH", 26, (0x8a, 0x8a, 0x8a), "left", kind="text")
    under.append(image_comp(sk.save(down_a(big, fw - 44, fh), "sx_vp_find_empty.png"), fx + 40, fy, fw - 44, fh,
                            shown("pb_find_state", 1, 3)))
    # SHIFT as it stands
    kr = panel.vp_keys()[gen_params.KB_KEYS.index("SHIFT")]
    for k, img in enumerate(kb_shift_images(kr[2], kr[3]), 1):
        under.append(image_comp(sk.save(img, "sx_vp_shift_%d.png" % k), kr[0], kr[1], kr[2], kr[3],
                                shown("kb_shift", k, 4)))
    # the pads: each row's and each title's
    push = sk.index["pb_push"]
    for x in gen_params.PB_LISTS:
        for r, (bx, by, bw, bh) in enumerate(panel.vp_rows(x) + [panel.vp_head(x)]):
            dk = "sx_vp_pad_%dx%d" % (bw, bh)
            if dk not in sk.defs:
                film_def(sk, dk, [Image.new("RGBA", (bw, bh), (0, 0, 0, 1))] * 2, bw, bh,
                         [act("Mouse Down", "Toggle Switch", "Tap"), act("Enter Pressed", "Toggle Switch", "Push")],
                         focus=True)
            tap = "pb%s_tap_%d" % (x, r + 1) if r < rows else "pb%s_head" % x
            c = placed_comp(dk, "Browser pad %s" % tap, bx, by, bw, bh, data=sk.index["pb_nav"], handles=[browse_h])
            c["handle remapping"]["map"] += [{"key": "Tap", "value": "Parameter %d" % sk.index[tap]},
                                            {"key": "Push", "value": "Parameter %d" % push}]
            over.append(c)
        # the scroll bar: the thumb's top (dragged), its end over it (display only: a touch goes through)
        bx, by, bw, bh = panel.vp_bar(x)
        dk = "sx_vp_bar_%dx%d" % (bw, bh)
        if dk not in sk.defs:
            top, end = bar_frames(bw, bh)
            film_def(sk, dk, top, bw, bh, [], focus=False)
            film_def(sk, dk + "_end", end, bw, bh, [], focus=False)["value"]["ignoreMousePresses"] = True
        over.append(placed_comp(dk, "Browser scroll bar %s" % x, bx, by, bw, bh, data=sk.index["pb%s_bar" % x],
                                handles=[browse_h]))
        over.append(placed_comp(dk + "_end", "Browser scroll bar end %s" % x, bx, by, bw, bh,
                                data=sk.index["pb%s_bar_end" % x], handles=[browse_h]))
    # OPTIONS
    ox, oy, ow, oh = panel.VP_OPTS
    picture_def(sk, "sx_vp_opts", sk.save(opts_image(ow, oh), "sx_vp_opts.png"), ow, oh, touch=True)
    opts = [placed_comp("sx_vp_opts", "Browser options", ox, oy, ow, oh, handles=shown("pb_opts", 1, 2))]
    sk.vp_parts = (under, over, opts)
    return sk.vp_parts


def build_page(sk, t):
    PAGE[0] = t
    cs = panel.controls(t)
    page = Image.new("RGBA", (panel.W * SS, panel.H * SS), BG + (255,))
    d = ImageDraw.Draw(page)
    for item in panel.ART[t]:
        if item[0] in ("frame", "lcd", "line", "band"):
            draw_art(d, item)
    for c in cs:
        if c.get("vp"):
            continue                                     # (the pop-over's: drawn in its picture, vp_pictures)
        if c["kind"] == "slider":
            draw_slider_slot(page, c)
        elif c["kind"] == "fader":
            draw_fader_box(page, c)
        elif c["kind"] == "popup" and c.get("tri"):
            draw_mod_triangle(d, c)
        elif c["kind"] == "popup" and c.get("face"):    # a popup that looks like a button (the MOD list's NEW)
            log_text("button", c["face"], 28, "center", c["x"] + c["w"] / 2, c["y"] + c["h"] / 2,
                     [c["x"], c["y"], c["w"], c["h"]])
            face = button_image(c["w"], c["h"], c["face"], 28, ORANGE, (17, 17, 17)).convert("RGBA")
            paste(page, face.resize((c["w"] * SS, c["h"] * SS), Image.LANCZOS), c["x"] * SS, c["y"] * SS)
        elif c["kind"] == "popup" and c.get("field") == "row":
            pass                                         # its box is part of its definition (shown with the row)
        elif c["kind"] == "popup":
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            paste(page, field_image(w, h).resize((w * SS, h * SS), Image.LANCZOS), x * SS, y * SS)
    for item in panel.ART[t]:
        if item[0] in ("header", "text", "ink"):
            draw_art(d, item)
    draw_vp_triangle(d, 2, 0, panel.VP_TRI)
    vp_pics = vp_pictures(sk)
    # static names under sliders and knobs
    for c in cs:
        if c.get("vp"):
            continue
        if c["kind"] == "slider" and c.get("label"):
            bw, bh, _, _, _ = slider_geom(c)
            text_at(d, c["x"] - 30, c["y"] + bh + 6, bw + 60, c["label"], c["fs"], INK, kind="control name")
        elif c["kind"] == "knob" and c.get("label"):
            text_at(d, c["cx"] - 80, c["cy"] + c["s"] / 2 + 4, 160, c["label"], c["fs"], INK, kind="control name")
    # the page as pick mode shows it: the bar drawn over it (its controls' pictures are cut from this)
    page_bar = page
    for c in cs:
        if c["kind"] == "modbar":
            page_bar = page.copy()
            draw_mod_bar(page_bar, c)
    # placements: key -> [(control, placement)]: a key can be on the page and in the pop-over
    placed = {}

    def put(c, entry):
        placed.setdefault(c["key"], []).append((c, entry))

    def pfx(c):
        """a definition's and image's name: the page's own, or the pop-over's (the same on every page, made once)"""
        return "sx_vp" if c.get("vp") else "sx_%d" % t
    wheel = sk.wheel          # the definitions that take the data wheel (FOCUS_RING): the film controls, option fields
    pics = []          # Image components added to every sub-page: (image, x, y, w, h, handles)
    pics_after = []    # components added to every sub-page as they are (the live waveform's columns)
    on_top = []        # components added last to every sub-page, over everything (the value pop-overs)
    vrects = {}        # key -> its value text's box (page px)

    def centre_x(o):
        if o["kind"] == "slider":
            return o["x"] + slider_geom(o)[0] / 2
        return o["cx"]

    def row_y(o):
        return o["y"] if o["kind"] == "slider" else o["cy"] - o["s"] / 2

    def room(c):
        """the value text's width: up to the default, never reaching the next control on the same row"""
        cx, best = centre_x(c), 10000
        for o in cs:
            if o is c or o["kind"] not in ("slider", "knob") or not o.get("value", True) or \
                    bool(o.get("vp")) != bool(c.get("vp")):         # (the pop-over and the page don't share a row)
                continue
            if abs(row_y(o) - row_y(c)) < 40:
                best = min(best, abs(centre_x(o) - cx))
        return best - 4

    def value_rect(c, box):
        """where the value text goes (page px), or None"""
        if not c.get("value", True):
            return None
        x, y, w, h = box
        vh = max(22, int(round(c.get("value_size", 17) * 0.8)))     # an MPC font height: its box a little less
        name_h = strip_h(c) if c.get("labels_by") else (c["fs"] if c.get("label") else 0)
        if c["kind"] == "slider":
            vw = min(c.get("vw", w + 50), room(c))
            ly = y + h + (6 + name_h + 4 if name_h else 6)
            return (x + w / 2 - vw / 2, ly + c.get("value_dy", 0), vw, vh)
        if c["kind"] == "knob" and c.get("value_side") == "right":    # beside the knob, left-aligned
            return (x + w + 6, y + h / 2 - vh / 2 + c.get("value_dy", 0), c.get("vw", 120), vh)
        if c["kind"] == "knob":
            vw = min(c.get("vw", w + 30), room(c))
            ly = y + h + (4 + name_h + 4 if name_h else 2)
            return (x + w / 2 - vw / 2, ly + c.get("value_dy", 0), vw, vh)
        return None

    def film_template(key):
        """the definition the framework made for this knob or slider (its touch actions: a double tap resets it or opens
        the value overlay, vst.json "double_tap"), else the first knob's or slider's"""
        pi = sk.index[key]
        for tab_def in sk.tabs_of(t):
            for child in tab_def["value"]["componentsData"]:
                ctype = child["componentData"]["type"]
                if child_param(child) == pi and ctype.startswith(("shKnob", "shSlider")):
                    return sk.defs[ctype]
        return next(dd for k2, dd in sk.defs.items() if k2.startswith(("shKnob", "shSlider")))

    def place_film(c, box, frames, numframes, value, orient="Vertical"):
        name = sk.save(strip(frames), "%s_%s.png" % (pfx(c), c["key"]))
        x, y, w, h = box
        vr = value
        m = FOCUS_MARGIN                           # the ring, under the art, shows around it
        ox0, oy0 = min(x - m, vr[0]) if vr else x - m, min(y - m, vr[1]) if vr else y - m
        ox1 = max(x + w + m, vr[0] + vr[2]) if vr else x + w + m
        oy1 = max(y + h + m, vr[1] + vr[3]) if vr else y + h + m
        tmpl = film_template(c["key"])
        ring = copy.deepcopy(find_sub(tmpl, "Focus"))
        focus_ring(ring, x - m - ox0, y - m - oy0, w + 2 * m, h + 2 * m)
        comps = [ring]
        film = copy.deepcopy(find_sub(tmpl, "Knob"))
        film["componentData"]["data"]["filmStrip"] = name
        film["componentData"]["data"]["numFrames"] = numframes
        film["componentData"]["data"]["dragOrientation"] = orient
        sub_bounds(film, x - ox0, y - oy0, w, h)
        comps.append(film)
        if vr:
            colour = c.get("value_colour", VALUE_COLOUR)
            just = "centredLeft" if c.get("value_side") == "right" or c["kind"] == "hslider" else \
                "horizontallyCentred verticallyCentred"
            comps.append(label_comp("Value", vr[0] - ox0, vr[1] - oy0, vr[2], vr[3], colour, c.get("value_size", 17),
                                    just))
        key = "%s_%s" % (pfx(c), c["key"])
        sk.add_def(key, comps, tmpl)
        put(c, (key, (ox0, oy0, ox1 - ox0, oy1 - oy0)))
        if not c.get("nofocus"):
            wheel.add(key)

    def place_buttons(c, rects, images):
        """an option list as image buttons, one per option (a radio group on the parameter)"""
        tmpl = None
        for k2, dd in sk.defs.items():
            if k2.startswith("shSeg_"):
                tmpl = dd
                break
        keys = {}
        first = c.get("first", 0)                  # option `first` is the first button (the ones before have none)
        nopts = len(panel.P[c["key"]]["options"])
        for i, (r, (off, on)) in enumerate(zip(rects, images), first):
            noff = sk.save(off, "%s_%s_%d_off.png" % (pfx(c), c["key"], i))
            non = sk.save(on, "%s_%s_%d_on.png" % (pfx(c), c["key"], i))
            comps = copy.deepcopy(tmpl["value"]["componentsData"])
            b = comps[0]["componentData"]["data"]
            b["onImage"], b["offImage"] = non, noff
            b["buttonId"], b["numButtonsInGroup"] = i, nopts
            sub_bounds(comps[0], 0, 0, r[2], r[3])
            key = "%s_%s_%d" % (pfx(c), c["key"], i)
            sk.add_def(key, comps, tmpl)
            keys[i] = (key, r)
            if c.get("focus"):
                wheel.add(key)                     # the browser's rows take the data wheel (gen_params PB_SEL_KEYS)
        put(c, ("seg", keys))

    for c in cs:
        vp_id = (c["key"], c["kind"], c.get("view")) if c.get("vp") else None
        if vp_id in sk.vp_done:              # the pop-over's control, made on an earlier page
            put(c, sk.vp_done[vp_id])
            continue
        if vp_id:
            n_before = len(placed.get(c["key"], []))
        k = c["kind"]
        p = panel.P[c["key"]]
        nopts = len(p.get("options", [])) or 2
        bg_img = vp_pics[c.get("view") or "browse"] if c.get("vp") else page_bar if c.get("when") else page
        if k == "slider":
            box, frames = slider_frames(bg_img, c)
            vrects[c["key"]] = value_rect(c, box)
            place_film(c, box, frames, len(frames), vrects[c["key"]])
        elif k == "knob":
            box, frames = knob_frames(bg_img, c, nopts)
            # MPC cuts a strip into image height / numFrames. 128 square frames with numFrames 127 is the stock
            # layout and draws right; any other count needs numFrames = the count, or each frame lands
            # height/numFrames - size px further down (the 130 px Pitch knob, 94 frames: 1.4 px a step, it crept up)
            nf = len(frames) - 1 if len(frames) == 128 and not c.get("detents") else len(frames)
            vrects[c["key"]] = value_rect(c, box)
            place_film(c, box, frames, nf, vrects[c["key"]])
        elif k == "hslider":
            box, frames = hslider_frames(bg_img, c)
            vr = c["value_rect"]
            vrects[c["key"]] = vr
            place_film(c, box, frames, len(frames), vr, "Horizontal")
        elif k == "fader":
            box, frames = fader_frames(page, c)
            vr = None
            if c.get("lcd"):
                vr = c["lcd"]
                c["value_colour"], c["value_size"] = "fffb9013", c.get("lcd_size", 19)
            place_film(c, box, frames, len(frames), vr)
        elif k in ("ckss", "lit"):
            box, (off, on) = ckss_images(page, c) if k == "ckss" else lit_images(page, c)
            put(c, ("switch", (sk.save(off, "sx_%d_%s_off.png" % (t, c["key"])),
                               sk.save(on, "sx_%d_%s_on.png" % (t, c["key"]))), box))
        elif k == "seg" and c.get("look") == "select":
            place_buttons(c, c["rects"], [select_images(r[2], r[3]) for r in c["rects"]])
        elif k == "seg":
            imgs = []
            for r, s, fs in zip(c["rects"], c["texts"], c.get("fss") or [c["fs"]] * len(c["texts"])):
                log_text("option button", s, fs, "center", r[0] + r[2] / 2, r[1] + r[3] / 2, list(r))
                off = button_image(r[2], r[3], s, fs, SEG_OFF, INK_DIM)
                if c["key"] == "kb_key" and s == "SHIFT":      # (its look by kb_shift: a picture under it, vp_pads)
                    off = Image.new("RGBA", (r[2], r[3]), (0, 0, 0, 0))
                imgs.append((off, button_image(r[2], r[3], s, fs, ORANGE, (17, 17, 17))))
            place_buttons(c, c["rects"], imgs)
        elif k == "button" and c["style"] == "clear":   # a tap zone over something else: nothing of its own to show
            off = on = Image.new("RGBA", (c["w"], c["h"]), (0, 0, 0, 0))
            put(c, ("trig", (sk.save(off, "%s_%s_off.png" % (pfx(c), c["key"])),
                             sk.save(on, "%s_%s_on.png" % (pfx(c), c["key"]))), (c["x"], c["y"], c["w"], c["h"])))
        elif k == "button":
            log_text("button", c["text"], c["fs"], "center", c["x"] + c["w"] / 2, c["y"] + c["h"] / 2,
                     [c["x"], c["y"], c["w"], c["h"]])
            fill, ink, fill_on, ink_on = STYLES[c["style"]]
            off = button_image(c["w"], c["h"], c["text"], c["fs"], fill, ink)
            on = button_image(c["w"], c["h"], c["text"], c["fs"], fill_on, ink_on)
            put(c, ("trig", (sk.save(off, "%s_%s_off.png" % (pfx(c), c["key"])),
                             sk.save(on, "%s_%s_on.png" % (pfx(c), c["key"]))), (c["x"], c["y"], c["w"], c["h"])))
        elif k == "wave":
            levels = int(p["max"]) + 1
            imgs = wave_strips(c["col_w"], c["h"], levels)
            tmpl = next(dd for k2, dd in sk.defs.items() if k2.startswith(("shKnob", "shSlider")))
            wdefs = []
            for part, img in zip(("top", "bot"), imgs):
                name = sk.save(img, "sx_wave_%d_%s.png" % (t, part))
                film = copy.deepcopy(find_sub(tmpl, "Knob"))
                film["componentData"]["data"].update({"filmStrip": name, "numFrames": levels,
                                                      "dragOrientation": "Vertical"})
                sub_bounds(film, 0, 0, c["col_w"], c["h"])
                wdef = sk.add_def("sx_%d_wave_%s" % (t, part), [film], tmpl)
                wdef["value"]["actions"] = []          # display only: a touch does nothing
                wdef["value"]["ignoreMousePresses"] = True
                wdefs.append(wdef["key"])
            first = {"top": sk.index["wf_1"], "bot": sk.index["wb_1"]}
            for i in range(c["cols"]):
                for part, dk in zip(("top", "bot"), wdefs):     # the bottom strip over the top one
                    pics_after.append({"version": 2, "componentData": {"version": 1, "name": "Wave %s %d" % (part, i + 1),
                                                                       "type": dk,
                                                                       "data": {"version": 1, "handleName": "Data"}},
                                       "handle remapping": {"version": 1, "map": [
                                           {"key": "Data", "value": "Parameter %d" % (first[part] + i)}]},
                                       "bounds": {"version": 2, "acceptsHWFocus": "No",
                                                  "showWhenDataModelInvalid": "Show", "whenVisible": "Always",
                                                  "boundsType": "Absolute",
                                                  "bounds": bstr(c["x"] + i * c["col_w"], c["y"], c["col_w"], c["h"]),
                                                  "additionalInvalidatingHandles": []}})
        elif k == "pop":
            on_top += pop_overs(sk, t, c, cs, vrects)
        elif k == "modbar":
            pass
        elif k == "readout":
            put(c, ("readout", c))
        elif k == "popup":
            put(c, ("popup", c))
        elif k == "picture":
            if WT_PICTURES:
                import wt_art
                n = p["max"] + 1
                for i in range(n):
                    img = wt_art.picture(i, c["w"], c["h"])
                    name = sk.save(img, "sx_wt_%d.png" % i)
                    pics.append((name, c["x"], c["y"], c["w"], c["h"],
                                 ["IndexedEnabling/%d/%d/Parameter %d" % (i, n, sk.index[c["key"]])]))
        if vp_id and len(placed.get(c["key"], [])) > n_before:
            sk.vp_done[vp_id] = placed[c["key"]][-1][1]
    # per-type name strips
    for by, labels, groups in (("osc_type", osc_labels, None), ("fx_type", fx_labels, None)):
        group = [c for c in cs if c.get("labels_by") == by]
        if not group:
            continue
        names = labels()
        rows = {}
        for i, c in enumerate(group):
            if c["kind"] == "slider":
                bw, bh, _, _, _ = slider_geom(c)
                cx, ly, maxw = c["x"] + bw / 2, c["y"] + bh + 6, c.get("lmaxw", 86)
            else:
                cx, ly, maxw = c["cx"], c["cy"] + c["s"] / 2 + 4, c.get("lmaxw", 120)
            rows.setdefault(ly, []).append((i, cx, maxw))
            lfs, lines, sh = c.get("lfs", 16), c.get("llines", 1), strip_h(c)
        n = len(names)
        pidx = sk.index[by]
        for o in range(n):
            for ly, items in rows.items():
                xs = [cx for _, cx, _ in items]
                rect = (min(xs) - 64, ly, max(xs) - min(xs) + 128, sh)
                img = label_strip(page, rect, [(cx, names[o][i] if i < len(names[o]) else "", maxw)
                                               for i, cx, maxw in items], lfs, lines)
                name = sk.save(img, "sx_%d_%s_lbl_%d_%d.png" % (t, by, o, int(ly)))
                pics.append((name, rect[0], rect[1], rect[2], rect[3],
                             ["IndexedEnabling/%d/%d/Parameter %d" % (o, n, pidx)]))
    bg_name = sk.save(down(page, panel.W, panel.H), "sx_bg_%d.png" % t)
    has_mod = any(c["kind"] == "modbar" for c in cs)
    marks, plates, veils, bar, ask, src_cells = mod_parts(sk, t, cs, page_bar) if has_mod else ([],) * 6
    # the popups drawn as the MOD source list: the page's own (MOD triangle, NEW) and the MOD list's rows' sources
    grids = set(c["key"] for c in cs if c["kind"] == "popup" and c["key"] in gen_params.GRID_LIST_KEYS)
    own_list = gen_params.mod_list_key(t) if gen_params.mod_list_key(t) in grids else None
    if own_list and not has_mod:
        src_cells = list_cells(sk, t)
    bar_hnds = tuple("Parameter %d" % sk.index[k] for k in ("mod_mode", "mod_sel", "mod_has", "mod_ask"))
    # the framework's own pictures for the MOD list's rows and question: panel_art draws all of it
    ml_hnds = tuple("Parameter %d" % sk.index[k] for k in
                    ["ml_row_%d" % (r + 1) for r in range(gen_params.ML_ROWS)] + ["ml_ask"])
    ask_hnd = "Parameter %d" % sk.index["mod_ask"]
    vp_hnds = tuple("Parameter %d" % sk.index[k] for k in ("vp_view", "vp_shown", "vp_back", "pb_find_state"))
    opts_hnd = "Parameter %d" % sk.index["pb_opts"]
    vp_under, vp_over, vp_opts = vp_pads(sk)
    lrects = mod_list_rects() if grids else None
    # the pop-over's pictures, over the page and pick mode's bar, under its controls; they take every other touch
    nviews = len(gen_params.VP_VIEWS)
    vp_comps = [placed_comp("sx_vp_%s" % v, "Pop-over %s" % v, 0, 0, panel.W, panel.H,
                            handles=["IndexedEnabling/%d/%d/Parameter %d" % (gen_params.VP_VIEWS.index(v.title()), nviews,
                                                                             sk.index["vp_view"])])
                for v in ("browse", "voice", "keys")]

    def placement(key, child, occ):
        """the placement of key this child of the framework's is: a key on the page and in the pop-over has a child (a
        button per option) for each, in layout order (the page's controls first), so the n-th of its kind is the n-th"""
        cands = placed[key]
        ct = child["componentData"]["type"]
        kind = ("seg", ct.rsplit("_", 1)[1]) if ct.startswith("shSeg_") else ct[:6]
        n = occ.get((key, kind), 0)
        occ[(key, kind)] = n + 1
        return cands[min(n, len(cands) - 1)]
    # rewrite every sub-page of this page
    for tab_def in sk.tabs_of(t):
        comps = tab_def["value"]["componentsData"]
        out = []
        occ = {}
        for child in comps:
            cd = child["componentData"]
            if cd["type"] == "Image" and cd["name"] == "Background":
                cd["data"]["image"] = bg_name
                out.append(child)
                continue
            pi = child_param(child)
            key = sk.order[pi] if pi is not None and pi < len(sk.order) else None
            ctype = cd["type"]
            if cd["type"] == "Image" and cd["name"] == "Mode" and \
                    any(h.endswith(bar_hnds + ml_hnds) for h in child["bounds"]["additionalInvalidatingHandles"]):
                continue                 # the framework's art for the bar's controls: the bar image has its own
            if cd["type"] == "Image" and cd["name"] == "Mode" and \
                    any(h.endswith(vp_hnds + (opts_hnd,)) for h in child["bounds"]["additionalInvalidatingHandles"]):
                continue                 # ... and for the pop-over's: its pictures have their own
            text_of = next((m["value"] for m in child["handle remapping"]["map"] if m["key"] == "Text"), None)
            row_field = next((k for k in gen_params.ML_SRC_KEYS if k in grids and
                              text_of == "Parameter %d" % sk.index[k]), None)
            if row_field and ctype.startswith("shPopField_"):
                # a MOD list row's source: the field's box and arrow are its own (hidden with the row), its text the source
                fdef = copy.deepcopy(sk.defs[ctype])
                lab = find_sub(fdef, "Label")
                w, h = [int(v) for v in child["bounds"]["bounds"].split()[2:]]
                fdef["key"] = "sx_%d_rowfield_%dx%d" % (t, w, h)
                if fdef["key"] not in sk.defs:
                    img = sk.save(field_image(w, h), "sx_rowfield_%dx%d.png" % (w, h))
                    comps = fdef["value"]["componentsData"]
                    comps.insert(comps.index(lab), image_comp(img, 0, 0, w, h))
                    lab["componentData"]["data"]["textStyle"]["colour"] = "fffb9013"
                    foc = find_sub(fdef, "Focus")
                    if foc:
                        focus_ring(foc, *[int(v) for v in foc["bounds"]["bounds"].split()])
                    lab["componentData"]["data"]["textStyle"]["font"]["height"] = float(field_height(ctype, *[
                        int(v) for v in lab["bounds"]["bounds"].split()[2:]]))
                    sk.new_defs.append(fdef)
                    sk.defs[fdef["key"]] = fdef
                cd["type"] = fdef["key"]
                out.append(child)
                continue
            if own_list and ctype.startswith("shPopField_") and text_of == "Parameter %d" % sk.index[own_list]:
                # the MOD triangle, NEW: the field's tap toggles the list, its picture is in the background (no text)
                fdef = copy.deepcopy(sk.defs[ctype])
                fdef["key"] = "sx_%d_modtri" % t
                fdef["value"]["componentsData"] = [cc for cc in fdef["value"]["componentsData"]
                                                   if cc["componentData"]["type"] != "Label"]
                if fdef["key"] not in sk.defs:
                    sk.new_defs.append(fdef)
                    sk.defs[fdef["key"]] = fdef
                cd["type"] = fdef["key"]
                out.append(child)
                continue
            if grids and ctype.startswith("shPopPanel_%d_" % t) and ctype[len("shPopPanel_%d_" % t):] in grids:
                r = lrects[0]
                child["bounds"]["bounds"] = bstr(*r)
                sub_bounds(find_sub(sk.defs[ctype], "Image"), 0, 0, r[2], r[3])
                out.append(child)
                continue
            opt_of = ctype[len("shPopOpt_%d_" % t):].rsplit("_", 1)[0] if ctype.startswith("shPopOpt_%d_" % t) else None
            if grids and opt_of in grids:
                o = int(ctype.rsplit("_", 1)[1])
                if o == 0 or o == len(panel.P[opt_of]["options"]) - 1:
                    continue             # no source, Rest: no cell (the engine sets one after a pick: none lit)
                r = lrects[1][o - 1]
                child["bounds"]["bounds"] = bstr(*r)
                sub_bounds(find_sub(sk.defs[ctype], "Button"), 0, 0, r[2], r[3])
                out.append(child)
                continue
            if key is None or key not in placed:
                out.append(child)        # popup panels/options, anything we don't restyle
                continue
            pc, pl = placement(key, child, occ)
            if pl[0] == "seg":
                if not ctype.startswith("shSeg_"):
                    out.append(child)
                    continue
                i = int(ctype.rsplit("_", 1)[1])
                if i not in pl[1]:
                    continue             # an option with no button (the browser's rows: the wheel's Up and Down)
                dk, r = pl[1][i]
                child["componentData"]["type"] = dk
                child["bounds"]["bounds"] = bstr(*r)
                out.append(child)
            elif pl[0] in ("trig", "switch"):
                if not (ctype.startswith("shTrig") or ctype.startswith("shToggle")):
                    out.append(child)
                    continue
                tdef = copy.deepcopy(sk.defs[ctype])
                tdef["key"] = "%s_%s_btn" % (pfx(pc), key)
                if panel.P[key].get("type") == "trigger" and not panel.P[key].get("momentary"):
                    # pick mode's buttons (gen_params.pick_trigger): the Button alone sets 1, once per tap, as a plate
                    # does. The framework's Toggle Switch action set it a second time (two "mod_done = 1" a fifth of a
                    # second apart, a Force, 2026-12-02), which MPC's UNDO history would take as two steps.
                    tdef["value"]["actions"] = [{"version": 2, "onAction": "Mouse Down", "handler": "Q-Link",
                                                 "handleName": "Data", "additionalData": "",
                                                 "handle remapping": {"version": 1, "map": []}}]
                btn = find_sub(tdef, "Button")
                btn["componentData"]["data"]["offImage"], btn["componentData"]["data"]["onImage"] = pl[1]
                x, y, w, h = pl[2]
                for comp in tdef["value"]["componentsData"]:
                    sub_bounds(comp, 0, 0, w, h)
                if tdef["key"] not in sk.defs:
                    sk.new_defs.append(tdef)
                    sk.defs[tdef["key"]] = tdef
                child["componentData"]["type"] = tdef["key"]
                child["bounds"]["bounds"] = bstr(x, y, w, h)
                out.append(child)
            elif pl[0] == "readout":
                c = pl[1]
                rdef = copy.deepcopy(sk.defs[ctype])
                rdef["key"] = "%s_%s_txt" % (pfx(pc), key)
                lab = find_sub(rdef, "Label")
                ts = lab["componentData"]["data"]["textStyle"]
                ts["font"]["height"] = float(c["size"])
                ts["colour"] = "ff" + c["colour"]
                ts["justification"] = {"left": "centredLeft", "center": "horizontallyCentred verticallyCentred",
                                       "right": "centredRight"}[c["align"]]
                sub_bounds(lab, 0, 0, c["w"], c["h"])
                if rdef["key"] not in sk.defs:
                    sk.new_defs.append(rdef)
                    sk.defs[rdef["key"]] = rdef
                child["componentData"]["type"] = rdef["key"]
                child["bounds"]["bounds"] = bstr(c["x"], c["y"], c["w"], c["h"])
                out.append(child)
            elif pl[0] == "popup":
                out.append(child)
            else:
                dk, rect = pl
                if not (ctype.startswith("shKnob") or ctype.startswith("shSlider")):
                    out.append(child)
                    continue
                child["componentData"]["type"] = dk
                child["bounds"]["bounds"] = bstr(*rect)
                out.append(child)
        # the per-option pictures go right after the background, under the controls
        pic_comps = [image_comp(*p) for p in pics] + copy.deepcopy(pics_after)
        # from the bottom: the page, its controls, the marks, the plates, the can't veils, the value pop-overs, pick
        # mode's bar and its controls, CL.ALL's question and its buttons, then any open popup list over all of it, and
        # the source list's marked cells over that
        def tier(c):
            ct = c["componentData"]["type"]
            if child_param(c) == sk.index["vp_open"]:
                return 5                 # the pop-over's triangle: over everything, open or not
            if ct.startswith(("shPopPanel_", "shPopOpt_")):
                return 3
            hs = c["bounds"].get("additionalInvalidatingHandles", [])
            if any(h.endswith(opts_hnd) for h in hs):
                return 6                 # the OPTIONS panel's switches: over its picture
            if any(h.endswith(vp_hnds) for h in hs):
                return 4
            if any(h.endswith(ask_hnd) for h in hs):
                return 2
            return 1 if any(h.endswith(bar_hnds) for h in hs) else 0
        rest = out[1:]
        tab_def["value"]["componentsData"] = (out[:1] + pic_comps + [c for c in rest if tier(c) == 0] +
                                              copy.deepcopy(marks + plates + veils + on_top + bar) +
                                              [c for c in rest if tier(c) == 1] + copy.deepcopy(ask) +
                                              [c for c in rest if tier(c) == 2] + copy.deepcopy(vp_comps) +
                                              copy.deepcopy(vp_under) + [c for c in rest if tier(c) == 4] +
                                              copy.deepcopy(vp_over + vp_opts) + [c for c in rest if tier(c) == 6] +
                                              [c for c in rest if tier(c) == 3] +
                                              copy.deepcopy(src_cells) + [c for c in rest if tier(c) == 5])
        for c in tab_def["value"]["componentsData"]:
            ct = c["componentData"]["type"]
            c["bounds"]["acceptsHWFocus"] = "Yes" if ct in wheel or ct.startswith("shPopField_") else "No"
    return len(cs)


_popup_px = {}


def popup_px(sk, list_key, tab, pkey, w, h):
    """one lettering size for a whole popup list: the largest (up to 28 px, the MOD source list's 34) at which its widest
    option fits its button"""
    if list_key not in _popup_px:
        f = lambda px: font(px)
        widest = max(panel.P[pkey]["options"], key=lambda o: f(20).getlength(o))
        px = 34 if pkey in gen_params.GRID_LIST_KEYS else 28
        while px > 12 and (f(px).getlength(widest) > w - 12 or px * 0.75 > h - 8):
            px -= 1
        _popup_px[list_key] = px
    return _popup_px[list_key]


def field_height(def_key, lw, lh, cap=46):
    """the MPC font height of a popup field's text (the selected option, in MPC's Titillium): the largest, up to cap,
    at which every option of every popup using this field fits its label whole (MPC height ~1.52 x font px)"""
    w, h = [int(v) for v in def_key[len("shPopField_"):].split("x")]
    opts = [o for t in range(len(panel.TABS)) for c in panel.controls(t)
            if c["kind"] == "popup" and (c["w"], c["h"]) == (w, h) for o in panel.P[c["key"]]["options"]]
    if not opts:
        return 22
    H = cap
    while H > 16:
        f = ImageFont.truetype(LIVE_FONT, int(round(H / 1.52)))
        if max(f.getlength(o) for o in opts) <= lw - 6 and H * 0.8 <= lh:
            break
        H -= 1
    return H


def restyle_popups(sk):
    """the popups' lists: Titillium lettering on the dark buttons, the selected option orange; the open list's panel
    dark with an orange rim; the field's value text orange"""
    n = 0
    for key, d in list(sk.defs.items()):
        if key.startswith("shPopOpt_"):
            rest = key[len("shPopOpt_"):]
            tab, rest = rest.split("_", 1)
            pkey, i = rest.rsplit("_", 1)
            if pkey not in panel.P or (pkey in gen_params.GRID_LIST_KEYS and
                                       int(i) in (0, len(panel.P[pkey]["options"]) - 1)):
                continue             # (the MOD list's option 0 and Rest have no cell: build_page leaves them out)
            label = panel.P[pkey]["options"][int(i)]
            btn = find_sub(d, "Button")
            w, h = [int(v) for v in btn["bounds"]["bounds"].split()[2:]]
            data = btn["componentData"]["data"]
            fs = popup_px(sk, key[len("shPopOpt_"):].rsplit("_", 1)[0], tab, pkey, w, h)
            log_text("popup list", label, fs, "center", w / 2, h / 2, [0, 0, w, h], page="popup " + pkey)
            # the MOD list's rows' source lists are all alike: one set of images for them all
            stem = "sx_po_mlsrc_%s" % i if pkey in gen_params.ML_SRC_KEYS else "sx_po_%s_%s_%s" % (tab, pkey, i)
            data["offImage"] = sk.save(button_image(w, h, label, fs, SEG_OFF, INK_DIM), stem + "_off.png")
            data["onImage"] = sk.save(button_image(w, h, label, fs, ORANGE, (17, 17, 17)), stem + "_on.png")
            n += 1
        elif key.startswith("shPopPanel_"):
            img = find_sub(d, "Image")
            w, h = [int(v) for v in img["bounds"]["bounds"].split()[2:]]
            pnl = Image.new("RGB", (w, h), (0x24, 0x24, 0x24))
            ImageDraw.Draw(pnl).rectangle((0, 0, w - 1, h - 1), outline=ORANGE, width=2)
            if key[len("shPopPanel_"):].split("_", 1)[1] in gen_params.GRID_LIST_KEYS:   # a MOD source list: headings
                (px0, py0, _, _), _, heads = mod_list_rects()
                big = Image.new("RGB", (w * SS, h * SS))
                big.paste(pnl.resize((w * SS, h * SS)))
                hd = ImageDraw.Draw(big)
                for (hx, hy, hw, hh), title in heads:
                    hx, hy = hx - px0, hy - py0
                    hd.text(((hx + hw / 2) * SS, (hy + hh / 2) * SS), title, font=font(26 * SS), fill=INK, anchor="mm")
                    hd.rectangle((hx * SS, (hy + hh - 3) * SS, (hx + hw) * SS, (hy + hh - 1) * SS), fill=panel.MOD_BLUE)
                    log_text("header", title, 26, "center", hx + hw / 2, hy + hh / 2, [hx, hy, hw, hh],
                             page="popup mod_pick_src")
                pnl = down(big, w, h)
            img["componentData"]["data"]["image"] = sk.save(pnl, "sx_pp_%s.png" % key[len("shPopPanel_"):])
        elif key.startswith("shPopField_"):
            lab = find_sub(d, "Label")
            if lab:
                ts = lab["componentData"]["data"]["textStyle"]
                lw, lh = [int(v) for v in lab["bounds"]["bounds"].split()[2:]]
                ts["colour"], ts["font"]["height"] = "fffb9013", float(field_height(key, lw, lh))
            foc = find_sub(d, "Focus")
            if foc:
                focus_ring(foc, *[int(v) for v in foc["bounds"]["bounds"].split()])
    return n


def prune(sk):
    defs = defs_list(sk.tui) + sk.new_defs
    used_types = set()
    for d in defs:
        for comp in d["value"].get("componentsData", []):
            used_types.add(comp["componentData"]["type"])
    for tab in sk.tui["pageData"]["tabs"]:
        used_types.add(tab["componentName"])
    keep = [d for d in defs if d["key"] in used_types]
    sk.tui["pageData"]["componentDefinitions"]["localComponentDefinitions"] = keep
    text = json.dumps(sk.tui)
    removed = 0
    for name in os.listdir(sk.skin):
        if name.endswith(".png") and ('"%s"' % name) not in text:
            os.remove(os.path.join(sk.skin, name))
            removed += 1
    return removed


def check_groups(sk):
    """every radio Button's group is its parameter's option count: MPC sends buttonId / (numButtonsInGroup - 1), and a
    group one short sent a value between two options, which the wrapper rounds toward the move (SurgeXXL's tap plates
    after mod_pick gained its Rest option: every other tap picked the next control, a Force, 2026-12-02)"""
    defs = {d["key"]: d for d in defs_list(sk.tui) + sk.new_defs}
    bad = set()
    def walk(comps, pi):
        for c in comps:
            p = child_param(c)
            p = pi if p is None else p
            d = defs.get(c["componentData"]["type"])
            if d:
                walk(d["value"].get("componentsData", []), p)
            elif c["componentData"]["type"] == "Button" and p is not None and p < len(sk.order):
                key = sk.order[p]
                n = c["componentData"]["data"].get("numButtonsInGroup", 1)
                opts = panel.P.get(key, {}).get("options")
                if n > 1 and opts and n != len(opts):
                    bad.add("%s: a group of %d, %d options" % (key, n, len(opts)))
    for tab in sk.tui["pageData"]["tabs"]:
        walk([{"componentData": {"type": tab["componentName"]}}], None)
    if bad:
        raise SystemExit("panel_art: radio buttons that don't match their parameter:\n  " + "\n  ".join(sorted(bad)))


def main():
    skin = sys.argv[1]
    sk = Skin(skin)
    n = 0
    for t in range(len(panel.TABS)):
        n += build_page(sk, t)
    restyle_popups(sk)
    check_groups(sk)
    write_fit_table()
    removed = prune(sk)
    json.dump(sk.tui, open(os.path.join(skin, "TUI.json"), "w"), indent=1)
    os.makedirs(os.path.join(ROOT, "build"), exist_ok=True)
    json.dump(TEXTS, open(os.path.join(ROOT, "build", "skin_texts.json"), "w"), indent=0)
    print("panel_art: %d controls on %d pages drawn, %d images written, %d unused removed" %
          (n, len(panel.TABS), len(sk.written), removed))


if __name__ == "__main__":
    main()
