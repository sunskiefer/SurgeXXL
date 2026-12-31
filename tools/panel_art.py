#!/usr/bin/env python3
"""Put SurgeXXL's skin together over the skeleton mpc-vst-plugins built from layout.conf.

    python3 tools/panel_art.py "<skin dir>/Plugin Skins"

The pictures come from Blender (tools/plates.py -> art/plates/): every page without its knobs, once with all keys dark
and once with all lit; the knob standing still, its ring dark and lit, for eight positions of its grip; the raised names
that depend on a type. This file
  - gives the screens their amber LCD look (dark glass, unlit cells just visible, the frame's shadow, window light);
  - turns the knob: 128 frames of the grip's own position, the white mark and the light up to it. One strip per size and
    kind of light, shared by all knobs (MPC keeps a decoded copy of every strip), square frames, numFrames 127, never
    taller than MPC's 16384 px;
  - cuts every key's dark and lit picture out of the two pages;
  - writes the controls into TUI.json, the live text in Roboto (the letters of the panel), the lists, the browser's rows;
  - puts the pages on MPC's eight tabs (a page's tab pressed again shows the tab's next page).
Images nothing uses any more are deleted. Needs Pillow and numpy.
"""
import copy
import json
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402

ROOT = panel.ROOT
PLATES = os.path.join(ROOT, "art", "plates")
FONT = os.path.join(ROOT, "art", "fonts", "Roboto-Medium-latin.ttf")
AMBER = "ffff9d28"
AMBER_DIM = "ffb86a12"
DARK = "ff1a0a00"
INK = np.array([1.0, .61, .15])
WT_PICTURES = os.environ.get("SXXL_WT_PICTURES", "1") != "0"
FRAMES = 128
RIBS, PHASES = 60, 8           # as tools/plates.py
EM = 1.17                      # JUCE's font height is ascent + descent; Roboto's is 1.17 of its em


def plate(name):
    return np.asarray(Image.open(os.path.join(PLATES, name + ".png")).convert("RGB")).astype(np.float32) / 255


def img(a):
    return Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype(np.uint8))


_fonts = {}


def font(px):
    if px not in _fonts:
        _fonts[px] = ImageFont.truetype(FONT, px)
    return _fonts[px]


# ------------------------------------------------------------------------------------------------ the LCD
def glass(w, h, small, ink=None):
    """an LCD's picture (h, w, 3) at page size; ink: its fixed drawing, (h * 2, w * 2) 0..1"""
    W, H = int(w) * 2, int(h) * 2
    t = np.zeros((H, W), np.float32) if ink is None else ink
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    gap = ((yy % 4 == 0) | (xx % 4 == 0)).astype(np.float32)
    u = np.hypot((xx - W / 2) / (W * .62), (yy - H * .62) / (H * .95))
    bl = np.clip(1 - u, 0, 1)[..., None]
    a = np.array([.062, .026, .006]) * (.55 + .9 * bl)
    if ink is not None:
        soft = np.asarray(Image.fromarray((t * 255).astype("uint8")).filter(ImageFilter.GaussianBlur(9))).astype(np.float32) / 255
        a = a + soft[..., None] * np.array([.20, .075, .008])
    al = t * (.97 - .42 * gap) + .022 * (1 - gap)
    a = a * (1 - al[..., None]) + np.array([1.0, .60, .12]) * (.86 + .14 * bl) * al[..., None]
    e = np.exp(-(yy / 2) / (5 if small else 7)) * .62 + np.exp(-(xx / 2) / 6) * .22 + np.exp(-((W - xx) / 2) / 6) * .16
    a = a * (1 - np.clip(e, 0, .8))[..., None]
    s0 = min(H * .62, 150)
    r = np.clip((s0 - (xx * .55 + yy) * (.62 if W > 500 else .5)) / s0, 0, 1)
    a = a + (r ** .8 * .085)[..., None]
    return a.reshape(H // 2, 2, W // 2, 2, 3).mean((1, 3))


def lcd_into(page, x, y, w, h, small, ink=None):
    x0, y0, x1, y1 = int(round(x + 3)), int(round(y + 3)), int(round(x + w - 3)), int(round(y + h - 3))
    page[y0:y1, x0:x1] = glass(x1 - x0, y1 - y0, small, ink)


# ------------------------------------------------------------------------------------------------ the knob's 128 positions
def smooth(x):
    x = np.clip(x, 0, 1)
    return x * x * (3 - 2 * x)


def knob_strip(size, bi):
    R, cell = panel.KNOB[size]
    n = cell * 2
    off = [plate("knob_%s_%d_off" % (size, p)) for p in range(PHASES)]
    on = [plate("knob_%s_%d_on" % (size, p)) for p in range(PHASES)]
    yy, xx = np.mgrid[0:n, 0:n] + .5
    dx, dy = xx - n / 2, n / 2 - yy
    rad = np.hypot(dx, dy)
    th = np.clip(np.degrees(np.arctan2(dx, dy)), -138, 138)
    a1 = np.hypot(*np.meshgrid(np.arange(cell) + .5 - cell / 2, np.arange(cell) + .5 - cell / 2))
    edge = R * 1.14
    alpha = np.clip((cell / 2 - .5 - a1) / (cell / 2 - .5 - edge), 0, 1)
    alpha = (smooth(alpha) * 255 + .5).astype(np.uint8)
    s = R * .93
    mw, r0, r1 = max(3.0, R * .052), s * .735, s * .875
    strip = Image.new("RGBA", (cell, cell * FRAMES))
    for i in range(FRAMES):
        ang = -135 + 270 * i / (FRAMES - 1)
        p = int(round((ang % (360 / RIBS)) / (360 / RIBS) * PHASES)) % PHASES
        lo, hi = (min(0, ang), max(0, ang)) if bi else (-135, ang)
        if hi - lo < 8 and bi:
            lo, hi = (lo + hi) / 2 - 4, (lo + hi) / 2 + 4
        q = 2.5
        w = smooth((th - (lo - (5 if lo <= -134.9 else 0)) + q) / (2 * q)) * smooth(((hi + (5 if hi >= 134.9 else 0)) - th + q) / (2 * q))
        f = off[p] + (on[p] - off[p]) * w[..., None]
        # the white mark, turned with the grip
        a = math.radians(ang)
        along, across = (dx * math.sin(a) + dy * math.cos(a)) / 2, (dx * math.cos(a) - dy * math.sin(a)) / 2
        m = np.clip(mw / 2 - np.abs(across) + .5, 0, 1) * np.clip(np.minimum(along - r0, r1 - along) + .5, 0, 1)
        f = f * (1 - m[..., None]) + np.array([.93, .91, .87]) * m[..., None]
        c = img(f).resize((cell, cell), Image.LANCZOS)
        c.putalpha(Image.fromarray(alpha))
        strip.paste(c, (0, i * cell))
    return strip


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


def sub(ctype, name, data, x, y, w, h, handles=None, when="Always"):
    return {"version": 2, "componentData": {"version": 1, "name": name, "type": ctype, "data": data},
            "handle remapping": {"version": 1, "map": []},
            "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show", "whenVisible": when,
                       "boundsType": "Absolute", "bounds": bstr(x, y, w, h), "additionalInvalidatingHandles": handles or []}}


def focus(w, h, outline=False):
    return sub("Focus", "Focus", {"version": 1, "backgroundColour": "00000000", "outlineColour": AMBER if outline else "00000000",
                                  "backgroundInset": 2.0, "outlineThickness": 2.0 if outline else 0.0}, 0, 0, w, h, when="WhenFocussed")


JUST = {"left": "centredLeft", "center": "horizontallyCentred verticallyCentred", "right": "centredRight"}


def label(x, y, w, h, size, colour=AMBER, align="center", handle="Data"):
    return sub("Label", "Value", {"version": 1, "textStyle": {
        "version": 1, "font": {"version": 1, "name": "Roboto", "style": "Regular", "height": round(size * EM, 1)},
        "colour": colour, "justification": JUST[align], "case": "Original"}, "type": "Value", "handleName": handle}, x, y, w, h)


def image_comp(name, x, y, w, h, handles=None):
    return sub("Image", "Picture", {"version": 2, "imageType": "Regular", "colour": "0", "image": name}, x, y, w, h, handles)


class Skin:
    def __init__(self, skin):
        self.skin = skin
        self.tui = json.load(open(os.path.join(skin, "TUI.json")))
        self.defs = {d["key"]: d for d in defs_list(self.tui)}
        self.order = [p["key"] for p in panel.PARAMS]
        self.index = {k: i for i, k in enumerate(self.order)}
        self.new, self.names = [], set()

    def save(self, im, name, **kw):
        if name not in self.names:
            im.save(os.path.join(self.skin, name), optimize=True, **kw)
            self.names.add(name)
        return name

    def add_def(self, key, comps, actions_from):
        if key not in self.defs:
            d = copy.deepcopy(actions_from)
            d["key"] = key
            d["value"]["componentsData"] = comps
            self.new.append(d)
            self.defs[key] = d
        return key

    def like(self, prefix):
        """a definition of the framework's, for its actions"""
        return next(d for k, d in self.defs.items() if k.startswith(prefix))


def place(child, key, x, y, w, h):
    c = copy.deepcopy(child)
    c["componentData"]["type"] = key
    c["bounds"]["bounds"] = bstr(x, y, w, h)
    return c


def names_strip(page, t, sheets, names, group):
    """for one option of the type: the group's raised names on this page's own plate -> [(rect, picture)] per row"""
    all_names = panel.type_names()
    blank, out = sheets["blank"], []
    rows = {}
    for i, c in enumerate(group):
        rows.setdefault(c["label_box"][1], []).append((names[i] if i < len(names) else "", c["label_box"]))
    for y, items in rows.items():
        x0, x1 = min(b[0] for _, b in items), max(b[0] + b[2] for _, b in items)
        cut = page[y:y + 44, x0:x1].copy()
        for s, b in items:
            if not s:
                continue
            i = all_names.index(s)
            n, i = divmod(i, 78)
            sx, sy = 12 + (i % 6) * 210, 12 + (i // 6) * 46 - 1
            w = min(b[2], 206)
            sx += (206 - w) // 2
            dx = b[0] - x0 + (b[2] - w) // 2
            d = sheets[n][sy:sy + 44, sx:sx + w] - blank[sy:sy + 44, sx:sx + w]
            cut[:, dx:dx + w] += np.where(np.abs(d).max(-1, keepdims=True) > .02, d, 0)
        out.append(((x0, y, x1 - x0, 44), img(cut)))
    return out


def popup_place(c, n):
    """(panel rect, [option rects]) on the page, beside the field where it fits, else over the page"""
    rh, g, pad, cw = 46, 4, 8, c["cw"]
    for cols in ([c["cols"]] if c["cols"] else range(1, 9)):
        rows = -(-n // cols)
        ph = rows * (rh + g) - g + 2 * pad
        below, above = 624 - (c["y"] + c["h"] + 4), c["y"] - 8
        if ph <= max(below, above) or (cols + 1) * (cw + g) > 1264:
            break
    pw = cols * (cw + g) - g + 2 * pad
    y = c["y"] + c["h"] + 4 if ph <= below else (c["y"] - 4 - ph if ph <= above else 624 - ph)
    x = max(4, min(c["x"], 1276 - pw))
    if y < 0 or pw > 1272:
        raise SystemExit("popup %s: %d options do not fit" % (c["key"], n))
    return (x, y, pw, ph), [(x + pad + (o // rows) * (cw + g), y + pad + (o % rows) * (rh + g), cw, rh) for o in range(n)]


def option_images(s, w, h):
    f, fs = font(28), 28
    while f.getlength(s) > w - 18 and fs > 22:
        fs -= 1
        f = font(fs)
    out = []
    for on in (False, True):
        im = Image.new("RGB", (w, h), (38, 17, 4) if not on else (255, 157, 40))
        d = ImageDraw.Draw(im)
        if on:
            for y in range(h):
                k = 1 - .22 * y / h
                d.line((0, y, w, y), fill=(int(255 * k), int(160 * k), int(38 * k)))
        d.text((12, h / 2), s, font=f, fill=(26, 10, 0) if on else (255, 157, 40), anchor="lm")
        out.append(im)
    return out


def row_picture(w, h):
    a = np.zeros((h, w, 3), np.float32)
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    a[:] = np.array([1.0, .62, .15])
    a *= (1.0 - .24 * yy / h)[..., None]
    gap = ((yy.astype(int) % 2 == 0) | (xx.astype(int) % 2 == 0))
    a *= (1 - .05 * gap)[..., None]
    im = img(a).convert("RGBA")
    m = Image.new("L", (w * 4, h * 4), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, w * 4 - 1, h * 4 - 1), 28, fill=255)
    im.putalpha(m.resize((w, h), Image.LANCZOS))
    return im


def build_page(sk, t, sheets):
    pid, cs = panel.PAGE_IDS[t], panel.controls(t)
    page, lit = plate(pid + "_off"), plate(pid + "_on")
    pops = {(c["x"], c["y"]): c for c in cs if c["kind"] == "popup"}
    for a in panel.ART[t]:
        if a[0] in ("lcd", "win", "big"):
            _, x, y, w, h = a
            ink = None
            W, H = int(round(x + w - 3)) - int(round(x + 3)), int(round(y + h - 3)) - int(round(y + 3))
            if (x, y) in pops:                       # the mark of a list
                im = Image.new("L", (W * 2, H * 2), 0)
                cx, cy = (W - 20) * 2, H
                ImageDraw.Draw(im).polygon([(cx - 17, cy - 9), (cx + 17, cy - 9), (cx, cy + 12)], fill=255)
                ink = np.asarray(im).astype(np.float32) / 255
            elif a[0] == "big":                      # lines between the rows
                im = Image.new("L", (W * 2, H * 2), 0)
                d = ImageDraw.Draw(im)
                for c in cs:
                    if c["kind"] == "row" and c["index"] % 7:
                        d.rectangle(((c["x"] - x - 3 + 6) * 2, (c["y"] - y - 3 + c["h"]) * 2, (c["x"] - x - 3 + c["w"] - 6) * 2,
                                     (c["y"] - y - 3 + c["h"]) * 2 + 1), fill=70)
                ink = np.asarray(im).astype(np.float32) / 255
            for p in (page, lit):
                lcd_into(p, x, y, w, h, a[0] == "win", ink)
    bg = sk.save(img(page), "sx_bg_%s.png" % pid)
    tab_defs = [sk.defs[tab["componentName"]] for tab in sk.tui["pageData"]["tabs"] if tab["componentName"].split("|")[0] == panel.TABS[t]]
    first = tab_defs[0]["value"]["componentsData"]
    kids = {}
    for ch in first:
        i = child_param(ch)
        if i is not None:
            kids.setdefault(ch["componentData"]["type"].split("_")[0], {}).setdefault(i, []).append(ch)

    def child(key, *types):
        for ty in types:
            if sk.index[key] in kids.get(ty, {}):
                return kids[ty][sk.index[key]][0]
        raise SystemExit("panel_art: %s: no %s in the skeleton (%s)" % (key, types, sorted(kids)))

    def data_child(key, tmpl):                       # a child like tmpl, on another parameter
        c = copy.deepcopy(tmpl)
        c["componentData"]["name"] = key
        for m in c["handle remapping"]["map"]:
            if m["key"] == "Data":
                m["value"] = "Parameter %d" % sk.index[key]
        return c

    knob_like, toggle_like = sk.like("shKnob20"), sk.like("shPopField")
    pics, out, over, lists = [], [], [], []
    for c in cs:
        k, key = c["kind"], c["key"]
        n = len(panel.P[key].get("options", []))
        if k == "knob":
            R, cell = panel.KNOB[c["size"]]
            name = "sx_knob_%s_%s.png" % (c["size"], "bi" if c["bi"] else "uni")
            if name not in sk.names:
                sk.save(knob_strip(c["size"], c["bi"]), name)
            bx, by = c["cx"] - cell // 2, c["cy"] - cell // 2
            vx, vy, vw, vh = c["value"]
            x0, x1 = min(bx, vx), max(bx + cell, vx + vw)
            w, h = x1 - x0, vy + vh - by
            d = sk.add_def("sx_knob_%s_%s_%d_%d_%d_%d" % (c["size"], "bi" if c["bi"] else "uni", w, h, vx - x0, c["opts"]), [
                focus(w, h),
                sub("Knob", "Knob", {"version": 5, "knobType": "FilmStrip", "filmStrip": name, "numFrames": FRAMES - 1, "invert": False,
                                     "dragOrientation": "Vertical", "handleName": "Data"}, bx - x0, 0, cell, cell),
                label(vx - x0, vy - by, vw, vh, 28 if c["opts"] else panel.VALUE_FS)], knob_like)
            out.append(place(child(key, "shKnob20"), d, x0, by, w, h))
        elif k == "seg":
            for i, (x, y, w, h) in enumerate(c["rects"]):
                box = (x - 3, y - 3, x + w + 3, y + h + 3)
                cut = [sk.save(img(p[box[1]:box[3], box[0]:box[2]]), "sx_%s_%s_%d_%s.png" % (pid, key, i, s)) for p, s in ((page, "off"), (lit, "on"))]
                src = [ch for ch in first if ch["componentData"]["type"] == "shSeg_%s_%d" % (key, i)][0]
                b = copy.deepcopy(sk.defs["shSeg_%s_%d" % (key, i)]["value"]["componentsData"])
                btn = [q for q in b if q["componentData"]["type"] == "Button"][0]
                btn["componentData"]["data"].update(offImage=cut[0], onImage=cut[1], buttonId=i, numButtonsInGroup=n)
                btn["bounds"]["bounds"] = bstr(0, 0, w + 6, h + 6)
                d = sk.add_def("sx_%s_%s_%d" % (pid, key, i), b, sk.defs["shSeg_%s_%d" % (key, i)])
                out.append(place(src, d, x - 3, y - 3, w + 6, h + 6))
        elif k == "key":
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            cut = [sk.save(img(p[y - 3:y + h + 3, x - 3:x + w + 3]), "sx_%s_%s_%s.png" % (pid, key, s)) for p, s in ((page, "off"), (lit, "on"))]
            src = child(key, *(("shToggle",) if n else ("shTrig", "shTrigger", "shButton")))
            fw = sk.defs[src["componentData"]["type"]]
            btn = copy.deepcopy([q for q in fw["value"]["componentsData"] if q["componentData"]["type"] == "Button"][0])
            btn["componentData"]["data"].update(offImage=cut[0], onImage=cut[1])
            btn["bounds"]["bounds"] = bstr(0, 0, w + 6, h + 6)
            d = sk.add_def("sx_%s_%s" % (pid, key), [focus(w + 6, h + 6), btn], fw)
            out.append(place(src, d, x - 3, y - 3, w + 6, h + 6))
        elif k == "readout":
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            pad = 6 if c["align"] == "center" else 12
            col = AMBER_DIM if key in ("wt_folder", "patch_cat", "pb_count") else AMBER
            src = child(key, "shReadout")
            d = sk.add_def("sx_text_%d_%d_%d_%s_%s" % (w, h, c["size"], c["align"], col), [label(pad, 0, w - 2 * pad, h, c["size"], col, c["align"])],
                           sk.defs[src["componentData"]["type"]])
            out.append(place(src, d, x, y, w, h))
        elif k == "touch":
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            comps = [focus(w, h, True)] + ([label(10, 0, w - 20, h, c["size"])] if c["size"] else [])
            d = sk.add_def("sx_touch_%d_%d_%d" % (w, h, c["size"]), comps, knob_like)
            (out if c["size"] else over).append(place(child(key, "shKnob20"), d, x, y, w, h))
        elif k == "row":
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            src = child(key, "shKnob20")
            d = sk.add_def("sx_row_%d_%d" % (w, h), [focus(w, h, True), label(12, 0, w - 16, h, 29, AMBER, "left")], toggle_like)
            out.append(place(src, d, x, y, w, h))
            pic = sk.save(row_picture(w - 4, h - 4), "sx_row_on.png")
            d = sk.add_def("sx_rowon_%d_%d" % (w, h), [focus(w, h, True), image_comp(pic, 2, 2, w - 4, h - 4),
                                                      label(12, 0, w - 16, h, 29, DARK, "left")], toggle_like)
            s = place(src, d, x, y, w, h)
            s["bounds"]["showWhenDataModelInvalid"] = "Show"
            s["bounds"]["additionalInvalidatingHandles"] = ["IndexedEnabling/%d/15/Parameter %d" % (c["index"], sk.index["pb_sel"])]
            over.append(s)
        elif k == "picture" and WT_PICTURES:
            import wt_art
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            base = page[y:y + h, x:x + w]
            for i in range(panel.P[key]["max"] + 1):
                name = "sx_wt_%d.png" % i
                p = np.asarray(wt_art.picture(i, w, h)).astype(np.float32) / 255      # white lines on black
                p = p.max(-1, keepdims=True)
                sk.save(img(base + p * (INK - base)).quantize(64, dither=Image.Dither.NONE), name)
                pics.append(image_comp(name, x, y, w, h, ["IndexedEnabling/%d/%d/Parameter %d" % (i, panel.P[key]["max"] + 1, sk.index[key])]))
        elif k == "popup":
            x, y, w, h = c["x"], c["y"], c["w"], c["h"]
            rect, opts = popup_place(c, n)
            field = [ch for ch in first if ch["componentData"]["type"].startswith("shPopField") and
                     any(m["key"] == "Text" and m["value"] == "Parameter %d" % sk.index[key] for m in ch["handle remapping"]["map"])][0]
            d = sk.add_def("sx_list_%d_%d_%d" % (w, h, c["size"]), [focus(w, h, True), label(14, 0, w - 50, h, c["size"], align="left", handle="Text")],
                           sk.defs[field["componentData"]["type"]])
            out.append(place(field, d, x, y, w, h))
            for ch in first:
                ty = ch["componentData"]["type"]
                if ty == "shPopPanel_%d_%s" % (t, key):
                    pan = glass(rect[2], rect[3], False)
                    pan = np.maximum(pan, np.array([.10, .045, .012]))
                    b = img(pan)
                    ImageDraw.Draw(b).rectangle((0, 0, rect[2] - 1, rect[3] - 1), outline=(255, 157, 40), width=2)
                    q = sk.defs[ty]["value"]["componentsData"][0]
                    q["componentData"]["data"]["image"] = sk.save(b, "sx_pop_%s_%s.png" % (pid, key))
                    q["bounds"]["bounds"] = bstr(0, 0, rect[2], rect[3])
                    lists.append(place(ch, ty, *rect))
                elif ty.startswith("shPopOpt_%d_%s_" % (t, key)) and ty.rsplit("_", 1)[0] == "shPopOpt_%d_%s" % (t, key):
                    i = int(ty.rsplit("_", 1)[1])
                    ims = option_images(panel.P[key]["options"][i], opts[i][2], opts[i][3])
                    q = [z for z in sk.defs[ty]["value"]["componentsData"] if z["componentData"]["type"] == "Button"][0]
                    q["componentData"]["data"].update(offImage=sk.save(ims[0], "sx_po_%s_%d_%d_off.png" % (key, opts[i][2], i)),
                                                      onImage=sk.save(ims[1], "sx_po_%s_%d_%d_on.png" % (key, opts[i][2], i)))
                    q["bounds"]["bounds"] = bstr(0, 0, opts[i][2], opts[i][3])
                    lists.append(place(ch, ty, *opts[i]))
    for by, names in (("osc_type", panel.osc_names), ("fx_type", panel.fx_names)):
        group = [c for c in cs if c.get("labels_by") == by]
        if group:
            all_ = names()
            for o, nm in enumerate(all_):
                for j, (r, im) in enumerate(names_strip(page, t, sheets, nm, group)):
                    f = sk.save(im, "sx_names_%s_%d_%d.png" % (by, o, j))
                    pics.append(image_comp(f, *r, handles=["IndexedEnabling/%d/%d/Parameter %d" % (o, len(all_), sk.index[by])]))
    back = copy.deepcopy(first[0])
    back["componentData"]["data"]["image"] = bg
    for d in tab_defs:
        d["value"]["componentsData"] = [back] + pics + out + over + lists
    return len(cs)


def regroup(sk):
    """the pages onto MPC's tabs: first every page's first Q-Link bank, then the further banks"""
    tabs = sk.tui["pageData"]["tabs"]
    qpath = os.path.join(sk.skin, "Q-Links.json")
    q = json.load(open(qpath))
    qmap = q["Screen Mode Q-Links"]["map"]
    old = [(tab, qm) for tab, qm in zip(tabs, qmap)]
    assert len(tabs) == len(qmap)
    for tab, qm in old:
        assert (tab["fnKeyIndex"] + 1, tab["fnKeySubIndex"] + 1) == (qm["Tab"], qm["SubTab"])
    new = []
    for ti, name in enumerate(panel.MPC_TABS):
        mine = [(tab["fnKeySubIndex"], tab["fnKeyIndex"], tab, qm) for tab, qm in old if panel.PAGES[tab["fnKeyIndex"]][1] == name]
        for si, (_, _, tab, qm) in enumerate(sorted(mine, key=lambda m: m[:2])):
            new.append((dict(tab, fnKeyIndex=ti, fnKeySubIndex=si), dict(qm, Tab=ti + 1, SubTab=si + 1)))
    sk.tui["pageData"]["tabs"] = [a for a, _ in new]
    q["Screen Mode Q-Links"]["map"] = [b for _, b in new]
    # two files with the same map: MPC reads "8by1" on the Force (one row of 8 knobs), the other on 4x4 machines
    for name in ("Q-Links.json", "Q-Links - 8by1.json"):
        json.dump(q, open(os.path.join(sk.skin, name), "w"), indent=1)


def prune(sk):
    defs = defs_list(sk.tui) + sk.new
    used = {c["componentData"]["type"] for d in defs for c in d["value"].get("componentsData", [])} | \
           {tab["componentName"] for tab in sk.tui["pageData"]["tabs"]}
    sk.tui["pageData"]["componentDefinitions"]["localComponentDefinitions"] = [d for d in defs if d["key"] in used]
    text, removed = json.dumps(sk.tui), 0
    for name in os.listdir(sk.skin):
        if name.endswith(".png") and ('"%s"' % name) not in text:
            os.remove(os.path.join(sk.skin, name))
            removed += 1
    return removed


def main():
    skin = sys.argv[1]
    sk = Skin(skin)
    sheets = {"blank": plate("names_blank")}
    for i in range(-(-len(panel.type_names()) // 78)):
        sheets[i] = plate("names_%d" % i)
    n = sum(build_page(sk, t, sheets) for t in range(len(panel.TABS)))
    regroup(sk)
    removed = prune(sk)
    json.dump(sk.tui, open(os.path.join(skin, "TUI.json"), "w"), indent=1)
    print("panel_art: %d controls on %d pages, %d images written, %d unused removed" % (n, len(panel.TABS), len(sk.names), removed))


if __name__ == "__main__":
    main()
