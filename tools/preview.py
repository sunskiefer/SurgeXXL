#!/usr/bin/env python3
"""Draw a page of the built skin as MPC would, from the skin's own TUI.json and pictures and the engine's own values.

    python3 tools/preview.py "<skin>/Plugin Skins" values.tsv "<component name>" out.png [open=<popup key>] [x2]

values.tsv: `engine_test <stage> --dump [key=value ...]` (key, value, text). For looking at a page before a Force does.
"""
import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402

FONT = os.path.join(panel.ROOT, "art", "fonts", "Roboto-Medium-latin.ttf")


def main():
    skin, tsv, name, out = sys.argv[1:5]
    opened = [a[5:] for a in sys.argv[5:] if a.startswith("open=")]
    tui = json.load(open(os.path.join(skin, "TUI.json")))
    defs = {d["key"]: d for d in tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]}
    vals, text = {}, {}
    for ln in open(tsv, encoding="utf-8", errors="replace"):
        k, v, t = (ln.rstrip("\n").split("\t") + ["", ""])[:3]
        vals[k], text[k] = v, t
    keys = [p["key"] for p in panel.PARAMS]

    def norm(i):
        if i >= len(keys):
            return 1.0 if pops[i - len(keys)] in opened else 0.0
        p = panel.P[keys[i]]
        try:
            v = float(vals.get(keys[i], 0))
        except ValueError:
            return 0.0
        if p.get("options"):
            return v / max(1, len(p["options"]) - 1)
        return (v - p["min"]) / ((p["max"] - p["min"]) or 1)
    pops = []
    for c in panel.C:
        if c["kind"] == "popup" and c["key"] not in pops:
            pops.append(c["key"])
    canvas = Image.new("RGBA", (1280, 628))

    def rect(b):
        return [int(v) for v in b.split()]

    def visible(c):
        for h in c["bounds"].get("additionalInvalidatingHandles", []):
            if h.startswith("IndexedEnabling/"):
                _, i, n, p = h.split("/")
                if int(round(norm(int(p.split()[1])) * (int(n) - 1))) != int(i):
                    return False
        return True

    def show(i):
        p = panel.P[keys[i]] if i < len(keys) else {}
        if p.get("display") == "string":
            return vals.get(keys[i], "")
        if p.get("options"):
            return p["options"][int(float(vals.get(keys[i], 0)))]
        return text.get(keys[i], "")

    def draw(c, x0, y0, maps):
        if not visible(c):
            return
        x, y, w, h = rect(c["bounds"]["bounds"])
        x, y = x + x0, y + y0
        ty, d = c["componentData"]["type"], c["componentData"].get("data", {})
        if ty == "Image":
            canvas.alpha_composite(Image.open(os.path.join(skin, d["image"])).convert("RGBA").resize((w, h)), (x, y))
        elif ty == "Knob":
            s = Image.open(os.path.join(skin, d["filmStrip"])).convert("RGBA")
            n = s.size[1] // s.size[0]
            f = int(round(max(0, min(1, norm(maps["Data"]))) * (n - 1)))
            canvas.alpha_composite(s.crop((0, f * s.size[0], s.size[0], (f + 1) * s.size[0])).resize((w, h)), (x, y))
        elif ty == "Button":
            v, n = norm(maps["Data"]), d["numButtonsInGroup"]
            on = int(round(v * (n - 1))) == d["buttonId"] if n > 1 else v >= .5
            canvas.alpha_composite(Image.open(os.path.join(skin, d["onImage"] if on else d["offImage"])).convert("RGBA").resize((w, h)), (x, y))
        elif ty == "Label":
            st = d["textStyle"]
            em = st["font"]["height"] / 1.17
            s = show(maps[d["handleName"]])
            f = ImageFont.truetype(FONT, em)
            if f.getlength(s) > w:
                print("  %s: %r is %.0f px in %d" % (name, s, f.getlength(s), w))
                while s and f.getlength(s + "...") > w:
                    s = s[:-1]
                s += "..."
            col = st["colour"]
            col = tuple(int(col[i:i + 2], 16) for i in (2, 4, 6))
            j = st["justification"]
            px, an = (x, "lm") if "Left" in j else ((x + w, "rm") if "Right" in j else (x + w / 2, "mm"))
            ImageDraw.Draw(canvas).text((px, y + h / 2), s, font=f, fill=col, anchor=an)
        elif ty in defs:
            m = {q["key"]: int(q["value"].split()[1]) for q in c["handle remapping"]["map"] if q["value"].startswith("Parameter")}
            for q in defs[ty]["value"]["componentsData"]:
                draw(q, x, y, m or maps)
    for c in defs[name]["value"]["componentsData"]:
        draw(c, 0, 0, {})
    canvas.convert("RGB").save(out)


if __name__ == "__main__":
    main()
