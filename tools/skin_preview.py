#!/usr/bin/env python3
"""A built SurgeXXL skin's pages as MPC would draw them, without a Force.

    python3 tools/skin_preview.py [--out DIR] [--pages N,N]        (after ./build.sh --skin-only)

For each page's first Q-Link sub-page: the background, the per-option pictures for the option each parameter is at
(IndexedEnabling: option 0, except what OPTION says), every control's filmstrip at the middle of its range (an option
knob or a switch at its first option), option buttons lit for the selected option, and MPC's live text (values,
readouts) with sample strings, in Titillium at MPC's scale (a font height / 1.52, mpc-vst-plugins
docs/COMMUNITY_SKINS.md). Popup lists stay closed. Writes DIR/page_N.png (default build/preview).

page_image() can instead draw a State: what the plugin itself reports (test/shot_host.c: every parameter's value and
display text), so the controls stand where they would and the texts are the plugin's own (tools/screenshots.py).
"""
import json
import math
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402
import panel_art  # noqa: E402
import text_audit  # noqa: E402

SKIN = os.path.join(panel.ROOT, "build", "skin", "L'Cronx - VST - SurgeXXL", "Plugin Skins")
OPTION = {"osc_type": 0, "fx_type": 1, "fb_config": 0, "lfo_shape": 0}     # which option the preview shows
SAMPLE = {"wt_name": "Sine Octaves HQ", "wt_folder": "FACTORY  Generated", "wave_info": "SWEEP 2    peak 10 %   late 0",
          "patch_browse": "Init Saw", "patch_cat": "FACTORY  Templates", "patch_name": "Init Saw",
          "mod_target": "Filter 1 Cutoff", "mod_info": "", "mod_src": "Voice LFO 1", "f1_type": "LP 24 dB",
          "f2_type": "HP 12 dB", "ws_type": "Soft", "fx_type": "Delay"}
VALUE = "-12.5 dB"
_fonts = {}
_pics = {}
FONT_DIV = 1.52             # MPC draws a font height h at h / 1.52 px (mpc-vst-plugins docs/COMMUNITY_SKINS.md)
INSET = 5                   # MPC (a JUCE Label's border) keeps left/right-justified text 5 px in from the box's edge


class State:
    """What MPC would show, by VST parameter index: the normalized values and the display texts (shot_host's snap)"""

    def __init__(self, snap):
        self.name = snap.get("name", "")
        self.values = snap["values"]
        self.display = snap["display"]

    def step(self, p, n):
        """the option (or filmstrip frame) of n that parameter p is at, as MPC rounds it"""
        v = min(1.0, max(0.0, self.values[p]))
        return int(v * (n - 1) + 0.5) if n > 1 else 0    # half up (MPC: the Pitch knob's 0.5 of 94 frames is 47)


def pic(path):
    """a skin picture, decoded once (an animation draws the same pictures many times)"""
    if path not in _pics:
        _pics[path] = Image.open(os.path.join(SKIN, path)).convert("RGBA")
    return _pics[path]


def font(px):
    px = max(4, int(round(px)))
    if px not in _fonts:
        _fonts[px] = ImageFont.truetype(panel_art.LIVE_FONT, px)
    return _fonts[px]


def rgb(argb):
    v = int(argb, 16)
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


def bounds(comp):
    return [float(v) for v in comp["bounds"]["bounds"].split()]


def page_image(tui, tab_key, order, defs, state=None):
    comps = defs[tab_key]["value"]["componentsData"]
    img = None
    value = {}

    def opt_of(p, n=2):
        if state is not None:
            return state.step(p, n)
        key = order[p] if p < len(order) else ""
        if key.endswith("__open"):
            return 0
        return OPTION.get(key, 0)

    def visible(comp):
        for h in comp["bounds"].get("additionalInvalidatingHandles", []):
            if h.startswith("IndexedEnabling/"):
                _, i, n, prm = h.split("/")
                if int(i) != opt_of(int(prm.split()[1]), int(n)):
                    return False
        return True

    for child in comps:
        cd = child["componentData"]
        if cd["type"] == "Image":
            if not visible(child):
                continue
            im = pic(cd["data"]["image"])
            x, y, w, h = bounds(child)
            if img is None:
                img = im.copy()
            else:
                img.alpha_composite(fit(im, w, h), (int(x), int(y)))
            continue
        d = defs.get(cd["type"])
        if d is None or not visible(child):
            continue
        param, text_param = None, None
        for m in child.get("handle remapping", {}).get("map", []):
            if str(m.get("value", "")).startswith("Parameter "):
                if m.get("key") == "Data":
                    param = int(m["value"].split()[1])
                elif m.get("key") == "Text":
                    text_param = int(m["value"].split()[1])
        key = order[param] if param is not None and param < len(order) else ""
        field = None
        if key.endswith("__open"):          # a popup's field: only its text, the popup's option (the widest)
            if text_param is None:
                continue
            field = order[text_param]
        cx, cy = bounds(child)[:2]
        for comp in d["value"]["componentsData"]:
            t = comp["componentData"]["type"]
            data = comp["componentData"]["data"]
            if field and t != "Label":
                continue
            x, y, w, h = bounds(comp)
            x, y = cx + x, cy + y
            if t == "Knob" and data.get("filmStrip"):
                strip = pic(data["filmStrip"])
                n = int(data["numFrames"])
                fh = strip.size[1] / (n + 1 if n == strip.size[1] / strip.size[0] - 1 else n)
                frames = int(round(strip.size[1] / fh))
                p = panel.P.get(key, {})
                if state is not None and param is not None:
                    i = state.step(param, frames)
                elif key.startswith(("wf_", "wb_")):
                    i = frames // 2
                elif p.get("options"):
                    i = 0
                else:
                    i = frames // 2
                img.alpha_composite(fit(strip.crop((0, int(i * fh), strip.size[0], int((i + 1) * fh))), w, h),
                                    (int(x), int(y)))
            elif t == "Button":
                group = data.get("numButtonsInGroup", 1)
                if state is not None and param is not None and not key.endswith("__open"):
                    on = (state.step(param, group) == data.get("buttonId") if group > 1
                          else state.values[param] > 0.5)
                else:
                    on = group > 1 and data.get("buttonId") == OPTION.get(key, 0)
                img.alpha_composite(fit(pic(data["onImage" if on else "offImage"]), w, h), (int(x), int(y)))
            elif t == "Image" and data.get("image"):
                img.alpha_composite(fit(pic(data["image"]), w, h), (int(x), int(y)))
            elif t == "Label":
                ts = data["textStyle"]
                if state is not None:
                    s = state.display[text_param if text_param is not None else param] if (
                        text_param is not None or param is not None) else ""
                elif field:
                    s = text_audit.sample_value(field)
                elif data.get("type") == "Name":
                    s = panel.P.get(key, {}).get("name", key)
                else:
                    s = SAMPLE.get(key) or text_audit.sample_value(key)
                draw_label(img, x, y, w, h, s, font(ts["font"]["height"] / FONT_DIV), rgb(ts["colour"]),
                           ts.get("justification", ""))
    return img


MIN_HSCALE = 0.7    # JUCE's Font::getDefaultMinimumHorizontalScaleFactor(): how far a Label narrows text before cutting


def mpc_fit(s, f, avail):
    """what MPC draws of s in avail px (a JUCE Label, one line: GlyphArrangement::addFittedText): (prefix, x scale,
    ellipsis). Text that fits is drawn as is; text that fits when narrowed to no less than MIN_HSCALE is narrowed just
    enough; anything longer is narrowed to MIN_HSCALE and cut (fitLineIntoSpace / insertEllipsis): glyphs come off the
    end until the rest plus three full-width dots fit, the dots starting where the last glyph removed started (so a
    space before it stays: "Same as ...")"""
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


def draw_label(img, x, y, w, h, s, f, colour, just):
    """a live text as MPC draws it: in the box less the Label's 5 px border, narrowed or cut to fit (mpc_fit)"""
    avail = w - 2 * INSET
    prefix, scale, cut = mpc_fit(s, f, avail)
    if scale == 1.0:
        dr = ImageDraw.Draw(img)
        if "Left" in just:
            dr.text((x + INSET, y + h / 2), s, font=f, fill=colour, anchor="lm")
        elif "Right" in just:
            dr.text((x + w - INSET, y + h / 2), s, font=f, fill=colour, anchor="rm")
        else:
            dr.text((x + w / 2, y + h / 2), s, font=f, fill=colour, anchor="mm")
        return
    pw = f.getlength(prefix)
    dots = 3 * f.getlength(".") if cut else 0
    tw = pw * scale + dots
    left = x + INSET if "Left" in just else (x + w - INSET - tw if "Right" in just else x + w / 2 - tw / 2)
    # JUCE narrows the glyph outlines: drawn 4x over and brought down to the narrowed width, rather than squeezing
    # pixels already antialiased; the layer's left edge at the text's sub-pixel start
    asc, desc = f.getmetrics()
    lh = asc + desc
    top = int(round(y + h / 2 - lh / 2))
    x0 = int(math.floor(left))
    k = 4
    big = font(f.size * k)
    ox = (left - x0) / scale * k
    layer = Image.new("RGBA", (int((pw + 4) * k + ox), lh * k), colour + (0,))
    ImageDraw.Draw(layer).text((ox, lh * k / 2), prefix, font=big, fill=colour, anchor="lm")
    layer = layer.resize((max(1, int(round(layer.size[0] * scale / k))), lh), Image.BOX)
    img.alpha_composite(layer, (x0, top))
    if cut:
        ImageDraw.Draw(img).text((left + pw * scale, top + lh / 2), "...", font=f, fill=colour, anchor="lm")


def fit(im, w, h):
    """MPC draws a picture (a filmstrip's frame too) at its own size from the box's corner, never stretched, and only
    inside the box (tools/screenshots.py check: a slider's 61 px frame in its 62 px box matches the capture exactly)"""
    w, h = int(w), int(h)
    return im if im.size[0] <= w and im.size[1] <= h else im.crop((0, 0, min(w, im.size[0]), min(h, im.size[1])))


def param_order():
    """the plugin's parameter keys in VST index order, as the wrapper has them (build/params.h: the port's, then the
    popups' "open" flags gen_vst.py appends)"""
    import re
    text = open(os.path.join(panel.ROOT, "build", "params.h")).read()
    body = text[text.index("PARAMS[] = {"):]
    return re.findall(r'^\s*\{"([^"]+)"', body, re.M)


def main():
    args = sys.argv[1:]
    out = os.path.join(panel.ROOT, "build", "preview")
    pages = list(range(len(panel.TABS)))
    if "--out" in args:
        out = args[args.index("--out") + 1]
    if "--pages" in args:
        pages = [int(v) for v in args[args.index("--pages") + 1].split(",")]
    os.makedirs(out, exist_ok=True)
    tui = json.load(open(os.path.join(SKIN, "TUI.json")))
    defs = {d["key"]: d for d in tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]}
    order = param_order()
    seen = set()
    for tab in tui["pageData"]["tabs"]:
        name = tab["componentName"].split("|")[0]
        if name not in panel.TABS or name in seen:
            continue
        seen.add(name)
        t = panel.TABS.index(name)
        if t not in pages:
            continue
        img = page_image(tui, tab["componentName"], order, defs)
        path = os.path.join(out, "page_%d.png" % t)
        img.convert("RGB").save(path)
        print(path)


if __name__ == "__main__":
    main()
