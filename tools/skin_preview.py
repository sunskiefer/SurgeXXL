#!/usr/bin/env python3
"""A built SurgeXXL skin's pages as MPC would draw them, without a Force.

    python3 tools/skin_preview.py [--out DIR] [--pages N,N]        (after ./build.sh --skin-only)

For each page's first Q-Link sub-page: the background, the per-option pictures for the option each parameter is at
(IndexedEnabling: option 0, except what OPTION says), every control's filmstrip at the middle of its range (an option
knob or a switch at its first option), option buttons lit for the selected option, and MPC's live text (values,
readouts) with sample strings, in Titillium at MPC's scale (a font height / 1.52, mpc-vst-plugins
docs/COMMUNITY_SKINS.md). Popup lists stay closed. Writes DIR/page_N.png (default build/preview).
"""
import json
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


def page_image(tui, tab_key, order, defs):
    comps = defs[tab_key]["value"]["componentsData"]
    img = None
    value = {}

    def opt_of(p):
        key = order[p] if p < len(order) else ""
        if key.endswith("__open"):
            return 0
        return OPTION.get(key, 0)

    def visible(comp):
        for h in comp["bounds"].get("additionalInvalidatingHandles", []):
            if h.startswith("IndexedEnabling/"):
                _, i, n, prm = h.split("/")
                if int(i) != opt_of(int(prm.split()[1])):
                    return False
        return True

    for child in comps:
        cd = child["componentData"]
        if cd["type"] == "Image":
            if not visible(child):
                continue
            pic = Image.open(os.path.join(SKIN, cd["data"]["image"])).convert("RGBA")
            x, y, w, h = bounds(child)
            if img is None:
                img = pic.copy()
            else:
                img.alpha_composite(pic.resize((int(w), int(h))), (int(x), int(y)))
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
                strip = Image.open(os.path.join(SKIN, data["filmStrip"])).convert("RGBA")
                n = int(data["numFrames"])
                fh = strip.size[1] / (n + 1 if n == strip.size[1] / strip.size[0] - 1 else n)
                frames = int(round(strip.size[1] / fh))
                p = panel.P.get(key, {})
                if key.startswith(("wf_", "wb_")):
                    i = frames // 2
                elif p.get("options"):
                    i = 0
                else:
                    i = frames // 2
                img.alpha_composite(strip.crop((0, int(i * fh), strip.size[0], int((i + 1) * fh))).resize((int(w), int(h))),
                                    (int(x), int(y)))
            elif t == "Button":
                on = data.get("numButtonsInGroup", 1) > 1 and data.get("buttonId") == OPTION.get(key, 0)
                pic = Image.open(os.path.join(SKIN, data["onImage" if on else "offImage"])).convert("RGBA")
                img.alpha_composite(pic.resize((int(w), int(h))), (int(x), int(y)))
            elif t == "Image" and data.get("image"):
                pic = Image.open(os.path.join(SKIN, data["image"])).convert("RGBA")
                img.alpha_composite(pic.resize((int(w), int(h))), (int(x), int(y)))
            elif t == "Label":
                ts = data["textStyle"]
                if field:
                    s = text_audit.sample_value(field)
                elif data.get("type") == "Name":
                    s = panel.P.get(key, {}).get("name", key)
                else:
                    s = SAMPLE.get(key) or text_audit.sample_value(key)
                f = font(ts["font"]["height"] / 1.52)
                just = ts.get("justification", "")
                dr = ImageDraw.Draw(img)
                if "Left" in just:
                    dr.text((x, y + h / 2), s, font=f, fill=rgb(ts["colour"]), anchor="lm")
                elif "Right" in just:
                    dr.text((x + w, y + h / 2), s, font=f, fill=rgb(ts["colour"]), anchor="rm")
                else:
                    dr.text((x + w / 2, y + h / 2), s, font=f, fill=rgb(ts["colour"]), anchor="mm")
    return img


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
