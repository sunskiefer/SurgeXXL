#!/usr/bin/env python3
"""How big SurgeXXL's lettering really is on the Force's screen, and how much room each piece has to grow.

    python3 tools/text_audit.py [--pages N,N] [--out DIR]       (after ./build.sh --skin-only)

Reads what the skin build drew (build/skin_texts.json, written by tools/panel_art.py: every string with its font px,
anchor and the box it must fit in) and the live text MPC draws (TUI.json Labels: values, readouts, with their font
heights; MPC's height is about 1.52 x a PNG/CSS font px, mpc-vst-plugins docs/COMMUNITY_SKINS.md). For each piece:

  - its letter height on the screen: the cap height for ALL-CAPS text, the x-height otherwise (what the eye reads),
    in px and in mm on the Force's 7" 1280x800 screen (~215.6 ppi);
  - how far it could grow (x1.0-3.0) before it meets a control, another piece of text, a frame line or the page edge,
    or leaves its own button or box, keeping its alignment (top, centre or bottom held, whichever lets it grow most).

Writes DIR/page_N.png (the page with each text outlined by legibility, and the room it has dotted) and prints a table
per page and a summary per kind of text. DIR defaults to build/text_audit.
"""
import json
import os
import statistics
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402
import panel_art  # noqa: E402

ROOT = panel.ROOT
SKIN = os.path.join(ROOT, "build", "skin", "L'Cronx - VST - SurgeXXL", "Plugin Skins")
PPI = 215.6                       # 7" 1280x800
MPC_PX = 1 / 1.52                 # an MPC Label font height -> font px
FONT = panel_art.FONT              # what panel_art draws
LIVE_FONT = panel_art.LIVE_FONT    # what MPC draws (values, readouts)
# letter height on the screen (mm) -> how it reads; the user could read 17 px ALL-CAPS headers (1.4 mm) and found a
# 1.9 mm x-height "on the small side" (2026-11-28)
BANDS = [(1.2, "painful", (230, 40, 40)), (1.6, "hard", (255, 140, 0)), (2.2, "small", (230, 210, 40)),
         (99, "ok", (60, 200, 80))]
SAMPLE_VALUE = "-12.5 dB"         # a value text for a control build/value_texts.tsv doesn't list
SAMPLES = {"wt_name": "Sine Octaves HQ", "wt_folder": "FACTORY  Generated", "wave_info": "SWEEP 2    peak 10 %   late 0",
           "patch_browse": "Init Saw", "patch_cat": "FACTORY  Templates", "patch_name": "Init Saw",
           "mod_target": "Filter 1 Cutoff", "mod_info": "LFO 1 can't modulate Osc 1 Type",
           "mod_slot": "NEW (12 used)"}
SAMPLES.update({"macro_%d_name" % (i + 1): "MACRO %d" % (i + 1) for i in range(8)})

_fonts = {}


def value_texts():
    """each control's widest value text: build/value_texts.tsv (`engine_test <stage> --values > build/value_texts.tsv`,
    the engine's own value text at 0, 1/4 .. 1 of each control's range), an option control's widest option"""
    out = {}
    path = os.path.join(ROOT, "build", "value_texts.tsv")
    if os.path.exists(path):
        for line in open(path, encoding="utf-8", errors="replace"):
            if "\t" not in line:
                continue
            key, txt = line.rstrip("\n").split("\t", 1)
            if txt.strip() and (key not in out or font(20, True).getlength(txt) > font(20, True).getlength(out[key])):
                out[key] = txt
    for p in panel.PARAMS:
        if p.get("options"):
            out[p["key"]] = max(p["options"], key=lambda o: font(20, True).getlength(o))
    return out


_values = None


def sample_value(key):
    global _values
    if _values is None:
        _values = value_texts()
    return SAMPLES.get(key) or _values.get(key, SAMPLE_VALUE)


def font(px, live=False):
    px = max(4, int(round(px)))
    k = (px, live)
    if k not in _fonts:
        _fonts[k] = ImageFont.truetype(LIVE_FONT if live else FONT, px)
    return _fonts[k]


def ink_box(s, px, live=False):
    """the text's ink extent (w, h) and its letter height (cap height for ALL CAPS, else x-height), at px"""
    f = font(px, live)
    lines = s.split("\n")
    w = max(f.getlength(ln) for ln in lines)
    lh = px * 1.15
    asc, desc = f.getmetrics()
    h = (len(lines) - 1) * lh + asc + desc * 0.3
    letters = [ch for ch in s if ch.isalpha()]
    caps = letters and all(ch.isupper() for ch in letters)
    b = f.getbbox("H" if caps or not letters else "x")
    return w, h, b[3] - b[1]


def mm(px):
    return px * 25.4 / PPI


def band(m):
    for lim, name, col in BANDS:
        if m < lim:
            return name, col
    return BANDS[-1][1], BANDS[-1][2]


def is_live(t):
    return t["kind"].startswith("live")


def rect_of(t, px):
    w, h, _ = ink_box(t["text"], px, is_live(t))
    w *= t.get("squeeze", 1.0)                 # drawn narrowed to fit (panel_art SQUEEZE)
    a = t["align"]
    x = t["ax"] - w / 2 if a == "center" else (t["ax"] - w if a == "right" else t["ax"])
    return [x, t["cy"] - h / 2, w, h]


def hits(a, b, pad=2):
    return a[0] < b[0] + b[2] + pad and b[0] < a[0] + a[2] + pad and a[1] < b[1] + b[3] + pad and b[1] < a[1] + a[3] + pad


def inside(a, b, pad=3):
    return a[0] >= b[0] + pad and a[1] >= b[1] + pad and a[0] + a[2] <= b[0] + b[2] - pad and a[1] + a[3] <= b[1] + b[3] - pad


# ------------------------------------------------------------------------------------------------ what is on a page
def obstacles(t):
    """the page's control graphics, frame borders and lines (x, y, w, h)"""
    out = []
    for c in panel.controls(t):
        k = c["kind"]
        if k == "slider":
            bw, bh, _, _, _ = panel_art.slider_geom(c)
            out.append([c["x"], c["y"], bw, bh])
        elif k == "knob":
            out.append([c["cx"] - c["s"] / 2, c["cy"] - c["s"] / 2, c["s"], c["s"]])
        elif k == "seg":
            out += [list(r) for r in c["rects"]]
        elif k in ("button", "popup") and c.get("style") != "clear":
            out.append([c["x"], c["y"], c["w"], c["h"]])
        elif k == "wave":
            out.append([c["x"], c["y"], c["cols"] * c["col_w"], c["h"]])
        elif k in ("fader", "ckss", "lit"):
            out.append(list(panel.touch_box(c)))
    for item in panel.ART[t]:
        if item[0] == "frame":
            _, x, y, w, h, _ = item
            out += [[x, y, w, 3], [x, y + h - 3, w, 3], [x, y, 3, h], [x + w - 3, y, 3, h]]
        elif item[0] == "line":
            out.append(list(item[1:5]))
        elif item[0] == "header":
            _, x, y, w, _ = item
            out.append([x, y + 26, w, 1])
    return out


def frames(t):
    return [list(item[1:5]) for item in panel.ART[t] if item[0] == "frame"]


def live_texts(tui):
    """MPC's own lettering: every Label of each page's first Q-Link sub-page, with its font height"""
    defs = {d["key"]: d for d in tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]}
    order = [p["key"] for p in panel.PARAMS]
    seen, out = set(), []
    for tab in tui["pageData"]["tabs"]:
        name = tab["componentName"].split("|")[0]
        if name not in panel.TABS or name in seen:
            continue
        seen.add(name)
        t = panel.TABS.index(name)
        pops = tuple("sx_%d_%s_" % (t, c["key"]) for c in panel.controls(t) if c["kind"] == "pop")
        for child in defs[tab["componentName"]]["value"]["componentsData"]:
            d = defs.get(child["componentData"]["type"])
            if not d or (pops and child["componentData"]["type"].startswith(pops)):   # a value pop-over: up alone
                continue
            key = None
            for m in child.get("handle remapping", {}).get("map", []):
                if m.get("key") == "Data" and str(m.get("value", "")).startswith("Parameter "):
                    i = int(m["value"].split()[1])
                    key = order[i] if i < len(order) else None
            if key is None or key.endswith("__open"):
                continue
            cx, cy = [float(v) for v in child["bounds"]["bounds"].split()[:2]]
            for comp in d["value"]["componentsData"]:
                cd = comp["componentData"]
                if cd["type"] != "Label":
                    continue
                ts = cd["data"]["textStyle"]
                x, y, w, h = [float(v) for v in comp["bounds"]["bounds"].split()]
                just = ts.get("justification", "")
                align = "left" if "Left" in just else ("right" if "Right" in just else "center")
                px = ts["font"]["height"] * MPC_PX
                s = sample_value(key)
                ax = cx + x + (w / 2 if align == "center" else (w if align == "right" else 0))
                out.append({"page": t, "kind": "live " + ("readout" if key in SAMPLES else "value"), "text": s,
                            "px": px, "align": align, "ax": ax, "cy": cy + y + h / 2, "box": [cx + x, cy + y, w, h],
                            "key": key, "mpc_height": ts["font"]["height"]})
    return out


# ------------------------------------------------------------------------------------------------ room to grow
def room(t, item, texts, obs, frs):
    """the largest factor (1.0..3.0) the item can grow by, and what stops it"""
    own_box = item.get("box")
    others = [o for o in texts if o is not item and o["page"] == item["page"]
              and not (abs(o["ax"] - item["ax"]) < 1 and abs(o["cy"] - item["cy"]) < 1)]   # same place: per-type names
    orects = [rect_of(o, o["px"]) for o in others]
    base = rect_of(item, item["px"])
    home = None
    for f in frs:
        if inside([item["ax"] - 1, item["cy"] - 1, 2, 2], f, 0):
            home = f if home is None or f[2] * f[3] < home[2] * home[3] else home
    best, why = 1.0, "-"
    f = 1.0
    while f <= 3.0 + 1e-9:
        r0 = rect_of(item, item["px"] * f)
        ok_any, reason = False, ""
        for hold in ("centre", "top", "bottom"):
            r = list(r0)
            if hold == "top":
                r[1] = base[1]
            elif hold == "bottom":
                r[1] = base[1] + base[3] - r[3]
            if r[0] < 0 or r[1] < 0 or r[0] + r[2] > panel.W or r[1] + r[3] > panel.H:
                reason = "page edge"
                continue
            if item["kind"] in ("button", "option button", "popup list") and own_box and not inside(r, own_box, 4):
                reason = "its button"
                continue
            if item["kind"] in ("type label", "live value", "live readout") and own_box and \
                    (r[0] < own_box[0] - 1 or r[0] + r[2] > own_box[0] + own_box[2] + 1):
                reason = "its box"
                continue
            if item["kind"] not in ("frame title",) and home and not inside(r, home, 4):
                reason = "frame"
                continue
            if any(hits(r, o) for o in obs if not (own_box and inside(o, own_box, -1))):
                reason = "a control"
                continue
            if any(hits(r, o) for o in orects):
                reason = "other text"
                continue
            ok_any = True
            break
        if not ok_any:
            why = reason
            break
        best = f
        f += 0.05
    else:
        why = "x3 cap"
    return round(best, 2), why


def main():
    args = sys.argv[1:]
    out_dir = os.path.join(ROOT, "build", "text_audit")
    pages = list(range(len(panel.TABS)))
    if "--out" in args:
        out_dir = args[args.index("--out") + 1]
    if "--pages" in args:
        pages = [int(v) for v in args[args.index("--pages") + 1].split(",")]
    os.makedirs(out_dir, exist_ok=True)
    baked = json.load(open(os.path.join(ROOT, "build", "skin_texts.json")))
    tui = json.load(open(os.path.join(SKIN, "TUI.json")))
    texts = [x for x in baked if isinstance(x["page"], int)] + live_texts(tui)
    popups = [x for x in baked if not isinstance(x["page"], int)]
    summary = {}
    print("Letter height on the Force (cap height for ALL CAPS, else x-height), mm at %.1f ppi. Bands: %s" %
          (PPI, ", ".join("%s < %.1f" % (n, l) for l, n, _ in BANDS[:-1])))
    for t in pages:
        obs, frs = obstacles(t), frames(t)
        page_texts = [x for x in texts if x["page"] == t]
        img = Image.open(os.path.join(SKIN, "sx_bg_%d.png" % t)).convert("RGB")
        d = ImageDraw.Draw(img)
        rows, done = [], set()
        for item in page_texts:
            sig = (item["kind"], round(item["ax"]), round(item["cy"]))
            if item["kind"] == "type label":         # per-type names at one place: the widest stands for them
                if sig in done:
                    continue
                same = [o for o in page_texts if (o["kind"], round(o["ax"]), round(o["cy"])) == sig]
                item = max(same, key=lambda o: ink_box(o["text"], o["px"], is_live(o))[0])
                done.add(sig)
            _, _, lh = ink_box(item["text"], item["px"], is_live(item))
            m = mm(lh)
            grow, why = room(t, item, page_texts, obs, frs)
            name, col = band(m)
            rows.append((item, m, grow, why))
            summary.setdefault(item["kind"], []).append((m, m * grow))
            r = rect_of(item, item["px"])
            if item["kind"].startswith("live"):
                d.text((r[0], r[1]), item["text"], font=font(item["px"], True), fill=(200, 160, 90))
            d.rectangle((r[0], r[1], r[0] + r[2], r[1] + r[3]), outline=col, width=2)
            g = rect_of(item, item["px"] * grow)
            if grow > 1.04:
                for x in range(int(g[0]), int(g[0] + g[2]), 6):
                    d.point([(x, g[1] + g[3])], fill=col)
        img.save(os.path.join(out_dir, "page_%d.png" % t))
        print("\n== %d %s  (%s)" % (t, panel.TABS[t], os.path.join(out_dir, "page_%d.png" % t)))
        print("   %-14s %-30s %6s %6s %6s  %-8s %s" % ("kind", "text", "px", "mm", "grow", "band", "stopped by"))
        for item, m, grow, why in sorted(rows, key=lambda r: r[1]):
            s = item["text"].replace("\n", " / ")
            print("   %-14s %-30s %6.1f %6.2f %5.2fx  %-8s %s" % (item["kind"][:14], s[:30], item["px"], m, grow,
                                                                band(m)[0], why))
    lists = {}
    for x in popups:
        lists.setdefault(x["page"], []).append(x)
    print("\n== popup lists (each fitted to its buttons)")
    for name, opts in sorted(lists.items()):
        hs = [mm(ink_box(o["text"], o["px"])[2]) for o in opts]
        print("   %-28s %3d options  %2d px  %.2f-%.2f mm  %s" % (name, len(opts), opts[0]["px"], min(hs), max(hs),
                                                               band(min(hs))[0]))
    print("\n== by kind: letter height now (min / median mm), and the largest every piece of that kind could grow to")
    for kind, v in sorted(summary.items()):
        now = [a for a, _ in v]
        fit = [b for _, b in v]
        print("   %-16s %3d pieces   now %.2f / %.2f mm   all could reach %.2f mm" %
              (kind, len(v), min(now), statistics.median(now), min(fit)))


if __name__ == "__main__":
    main()
