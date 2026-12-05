#!/usr/bin/env python3
"""The README's pictures, rendered from the plugin itself: no Force needed, so they follow every change to the pages.

    python3 tools/screenshots.py [all|osc|pages|popover|browse|anim|mod|check]... [--out DIR] [--keep] [--rebuild]
                                                                                                    [--patch NAME]
                                                                                     (after ./build.sh --skin-only)

The plugin (wrapper and engine, test/shot_host.c, built for this machine with the offline tests) is driven by a script,
as MPC would drive it: a patch loaded, controls turned, notes played. At each moment it reports what MPC would show:
every parameter's value (where a knob or slider stands, which button is lit, each waveform column) and its display
text. tools/skin_preview.py draws that with the skin's own pictures and Titillium at MPC's scale; the parts MPC draws
around the plugin (the track and plugin bar above, the page tabs below) come from a real capture of a Force.

  osc     docs/img/osc.png: the OSC page (1280x628, the catalog's shape), in the state of the capture, and
          docs/img/osc-force.png: the same in the Force's frame, the mockup of the capture (check compares the two)
  pages   docs/img/pages.png: the eight pages (2 x 4, half size), with a factory patch loaded
  popover docs/img/popover.png: the VOICE / PATCH pop-over's BROWSE and VOICE over the OSC page (half size)
  browse  docs/img/popover.gif: the pop-over used step by step, as mod's: opened from the OSC page, a type and a patch
          picked, the data wheel stepping through the patches, REVERT, VOICE, CLOSE
  anim    docs/img/waveform.gif: the OSC page while its controls turn, the live waveform redrawn as on the device
  mod     docs/img/mod-pick.gif and mod-edit.gif: the MOD corner used step by step (a tap marker where the finger goes,
          the step under the page): routing LFO 1 from the OSC page; editing and clearing routings on FILTER
  check   the OSC page rendered in the capture's state against the capture itself: the share of identical pixels, and
          a picture of the differences (build/screenshots/check_diff.png)

What a rendering can't show: how often MPC repaints (on the device the waveform may arrive in fewer, larger steps), and
the plugin's timing on the Force: the line under the waveform shows the capture's figures (DEVICE_TIMING), not this
machine's. The pictures are mockups and are labelled as such in the README.

pages.png has routings of its own (MOCK_MODS, made through pick mode as a hand would) besides the patch's, so the
pages show their blue dots and the MOD page a list. Pick mode's buttons are set to 1 only, as the Force's touch sends
them: a press and release (tap) would send the 0 MPC's UNDO sends, and undo the press.
"""
import json
import math
import os
import platform
import re
import shutil
import subprocess
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_params  # noqa: E402
import panel  # noqa: E402
import panel_art  # noqa: E402
import skin_preview as sp  # noqa: E402

ROOT = panel.ROOT
MPC_VST = os.environ.get("MPC_VST", os.path.join(ROOT, "third_party", "mpc-vst-plugins"))
STAGE = os.path.join(ROOT, "build", "stage")
PLUGIN_DIR = os.path.join(STAGE, "Synths", "plugin")
WORK = os.path.join(ROOT, "build", "screenshots")
# A screenshot of a Force (MPC 3.x) with SurgeXXL's OSC page open: 1280x800, the plugin's area 1280x628 at y=110
CAPTURE = os.path.join(ROOT, "docs", "img", "CAPTURE_20261128_162437.png")
AREA_Y = 110
DEVICE_TIMING = "peak 15 %   late 0"   # the capture's timing line (the Force's own measurement)
FPS = 25
BLOCK_S = 128 / 44100.0

# The capture's state: the init patch, Classic, these slider positions (a Q-Link moves 1/128 of the range a step),
# the display tapped twice (sweep 2 -> 4 -> 8)
CAPTURE_STATE = """
wait
set osc_p1 0.734375
set osc_p2 0.5703125
set osc_p3 0.1484375
set osc_p4 0
set osc_p5 0.4453125
tap wave_tap
tap wave_tap
run 600
"""
# pages.png: a factory patch, each page as it opens
PAGES_PATCH = "Harmonic Sweep"   # --patch NAME for another
PAGES_STATE = """
wait
pick patch {patch}
tap patch_load
wait
run 600
"""


# ---------------------------------------------------------------------------------------------------- pick mode
# shot_host lines that do what a hand does in pick mode (src/engine.cpp, Pick mode). Values are normalized as MPC sends
# them: an option n of N at n / (N - 1).
def norm(key, n):
    return n / float(len(panel.P[key]["options"]) - 1)


def src_number(name):
    return gen_params.MOD_PICK_NAMES.index(name) + 1


def target_number(key):
    return gen_params.MOD_TARGETS.index(key) + 1


def press(key):
    """a pick mode button: 1, once (the Force's Q-Link action), then a pause, so the next press counts (kGestureFrames)"""
    return ["set %s 1" % key, "run 160"]


def open_list(t):
    lk = gen_params.mod_list_key(t)
    return ["set %s__open 1" % lk, "run 4"]


def pick_source(t, name):
    """a source's cell tapped in page t's open list (the wrapper closes the list)"""
    lk = gen_params.mod_list_key(t)
    return ["set %s %.6f" % (lk, norm(lk, src_number(name))), "run 4"]


def tap_plate(key):
    return ["set mod_pick %.6f" % norm("mod_pick", target_number(key)), "run 100"]   # (the flash: a quarter second)


def set_depth(d):
    return ["set mod_depth %.6f" % ((d + 1) / 2), "run 2"]


def route(t, name, targets):
    """source `name` routed to each (target key, depth) through page t's list, then DONE"""
    out = open_list(t) + pick_source(t, name)
    for key, d in targets:
        out += tap_plate(key) + set_depth(d)
    return out + press("mod_done")


# pages.png's routings, besides the patch's own: something on most pages (the targets as the pages show them: oscillator
# 1, LFO 1, FX slot A1)
MOCK_MODS = [
    ("LFO 1", [("osc_pitch", 0.08), ("f1_cutoff", 0.35)]),
    ("Filter EG", [("f2_cutoff", 0.45), ("osc_p1", -0.3)]),
    ("Velocity", [("mix_o1", 0.3), ("aeg_a", -0.2)]),
    ("Mod Wheel", [("lfo_rate", 0.5), ("ws_drive", 0.4)]),
    ("S-LFO 1", [("sc_pan", 0.6), ("fx_p1", 0.25)]),
    ("Macro 1", [("f1_res", 0.3), ("portamento", 0.5)]),
]


def mock_mods():
    lines = []
    for name, targets in MOCK_MODS:
        lines += route(0, name, targets)
    return "\n".join(lines) + "\n"


def update(src, dst):
    """copy only a changed file: an unchanged one keeps its time, so ninja doesn't rebuild Surge"""
    new = open(src, "rb").read()
    if not os.path.exists(dst) or open(dst, "rb").read() != new:
        open(dst, "wb").write(new)


def build_driver():
    """test/shot_host.c built for this machine, in the plugin folder of the test stage (as test/run_tests.sh does)"""
    machine = platform.machine()
    if machine in ("aarch64", "arm64"):
        bdir, extra = os.path.join(ROOT, "build", "arm64"), ["-DCMAKE_TOOLCHAIN_FILE=%s/tools/aarch64-zig.cmake" % ROOT]
    else:
        bdir, extra = os.path.join(ROOT, "build", "x86"), []
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "gen_params.py")], stdout=subprocess.DEVNULL)
    subprocess.check_call([sys.executable, os.path.join(MPC_VST, "tools", "gen_vst.py"), "vst.json", "--params-h"],
                          cwd=ROOT, stdout=subprocess.DEVNULL)
    gen = os.path.join(ROOT, "build", "gen")
    os.makedirs(gen, exist_ok=True)
    update(os.path.join(ROOT, "build", "params.h"), os.path.join(gen, "params.h"))
    tmp = os.path.join(gen, "vst2_wrap.c.new")
    subprocess.check_call([sys.executable, os.path.join(ROOT, "tools", "wrap_chunk.py"), MPC_VST, tmp],
                          stdout=subprocess.DEVNULL)
    update(tmp, os.path.join(gen, "vst2_wrap.c"))
    os.remove(tmp)
    if not os.path.exists(os.path.join(bdir, "CMakeCache.txt")):
        subprocess.check_call(["cmake", "-S", ROOT, "-B", bdir, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                               "-DSXXL_TESTS=ON"] + extra, stdout=subprocess.DEVNULL)
    else:
        subprocess.check_call(["cmake", "-S", ROOT, "-B", bdir, "-DSXXL_TESTS=ON"], stdout=subprocess.DEVNULL)
    # Surge's build reruns a few steps every time (its version info, LuaJIT's tools), then relinks everything: build
    # only when the driver is missing or older than what goes into it
    exe = os.path.join(bdir, "shot_host")
    inputs = [os.path.join(d, f) for d in (os.path.join(ROOT, "src"), gen, os.path.join(MPC_VST, "wrapper"))
              for f in os.listdir(d)] + [os.path.join(ROOT, "test", "shot_host.c"), os.path.join(ROOT, "CMakeLists.txt")]
    if "--rebuild" in sys.argv or not os.path.exists(exe) or \
            os.path.getmtime(exe) < max(os.path.getmtime(f) for f in inputs if os.path.isfile(f)):
        subprocess.check_call(["ninja", "-C", bdir, "shot_host"])
    if not os.path.exists(os.path.join(PLUGIN_DIR, "data", "configuration.xml")):
        os.makedirs(PLUGIN_DIR, exist_ok=True)
        subprocess.check_call([os.path.join(ROOT, "tools", "stage_data.sh"), PLUGIN_DIR, "--link"])
    shutil.copy(os.path.join(bdir, "shot_host"), os.path.join(PLUGIN_DIR, "shot_host"))


def run_script(script):
    """the states the script's snaps report, from a fresh user folder (no display.conf from an earlier run)"""
    shutil.rmtree(os.path.join(STAGE, "SurgeXXL"), ignore_errors=True)
    env = {k: v for k, v in os.environ.items() if k not in ("HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                                                            "XDG_DOCUMENTS_DIR")}
    out = subprocess.run(["./shot_host"], cwd=PLUGIN_DIR, input=script, capture_output=True, text=True, env=env)
    if out.returncode:
        sys.exit("shot_host failed:\n" + out.stderr)
    states = [sp.State(json.loads(line)) for line in out.stdout.splitlines() if line.startswith("{")]
    info = sp.param_order().index("wave_info")
    for st in states:   # the timing under the waveform: the device's, from the capture, not this machine's
        st.display[info] = re.sub(r"peak .*", DEVICE_TIMING, st.display[info])
    return states


class Skin:
    def __init__(self):
        self.tui = json.load(open(os.path.join(sp.SKIN, "TUI.json")))
        self.defs = {d["key"]: d for d in self.tui["pageData"]["componentDefinitions"]["localComponentDefinitions"]}
        self.order = sp.param_order()
        self.tabs = {}   # page name -> its first Q-Link sub-page's tab
        for tab in self.tui["pageData"]["tabs"]:
            self.tabs.setdefault(tab["componentName"].split("|")[0], tab["componentName"])

    def page(self, name, state):
        return sp.page_image(self.tui, self.tabs[name], self.order, self.defs, state).convert("RGB")


def in_frame(page):
    """a rendered page in the Force's screen, as in the capture: MPC's own bars above and below"""
    frame = Image.open(CAPTURE).convert("RGB")
    frame.paste(page, (0, AREA_Y))
    return frame


def capture_area():
    return Image.open(CAPTURE).convert("RGB").crop((0, AREA_Y, 1280, AREA_Y + 628))


def compare(a, b):
    d = ImageChops.difference(a, b).convert("L")
    h = d.histogram()
    n = float(sum(h))
    return h[0] / n, sum(h[:17]) / n, d


def do_check(skin):
    state = run_script(CAPTURE_STATE + "snap osc\n")[0]
    page = skin.page("OSC", state)
    same, near, d = compare(page, capture_area())
    os.makedirs(WORK, exist_ok=True)
    d.point(lambda v: min(255, v * 4)).save(os.path.join(WORK, "check_diff.png"))
    page.save(os.path.join(WORK, "check_render.png"))
    print("check: %.2f %% of the plugin's pixels identical to the capture, %.2f %% within 16 levels"
          % (100 * same, 100 * near))
    print("       differences: %s" % os.path.join(WORK, "check_diff.png"))
    return same


def do_osc(skin, out):
    state = run_script(CAPTURE_STATE + "snap osc\n")[0]
    page = skin.page("OSC", state)
    for name, im in (("osc.png", page), ("osc-force.png", in_frame(page))):
        path = os.path.join(out, name)
        im.save(path, optimize=True)
        print(path)


def do_pages(skin, out, patch=PAGES_PATCH):
    state = run_script(PAGES_STATE.format(patch=patch) + mock_mods() + "run 200\nsnap pages\n")[0]
    gap, w, h = 12, 640, 314
    sheet = Image.new("RGB", (2 * w + gap, 4 * h + 3 * gap), (24, 24, 24))
    for i, name in enumerate(panel.TABS):
        page = skin.page(name, state).resize((w, h), Image.LANCZOS)
        sheet.paste(page, ((i % 2) * (w + gap), (i // 2) * (h + gap)))
    path = os.path.join(out, "pages.png")
    sheet.save(path, optimize=True)
    print(path)


# popover.png: the VOICE / PATCH pop-over over the OSC page, as one picture at half size: BROWSE (opened on the loaded
# patch's source and type, then SOURCE All tapped: its type's patches of every source, grouped by source, SOURCE framed:
# the data wheel's), the keyboard with a search typed, VOICE
POPOVER_STATE = """
wait
pick patch {patch}
tap patch_load
wait
run 100
tap vp_open
run 10
snap opened
tap pbs_tap_1
run 10
snap browse
tap pb_find_open
{typing}
run 10
snap keys
set kb_key 0
run 10
set vp_page 1
run 10
snap voice
"""
POPOVER_SEARCH = "warm"     # (popover.png: the loaded patch's Pads)
STORY_SEARCH = "organ"      # (popover.gif: BROWSE_TYPE's, of every source)


def typing(text):
    """the keyboard's keys for text, as MPC sends a tap on each"""
    return "\n".join(sel("kb_key", gen_params.KB_KEYS.index(" " == ch and "SPACE" or ch.upper()) + 1) + "\nrun 10"
                     for ch in text)


def popover_states(patch):
    return run_script(POPOVER_STATE.format(patch=patch, typing=typing(POPOVER_SEARCH)))


def do_popover(skin, out, patch=PAGES_PATCH):
    states = popover_states(patch)[1:]
    gap, w, h = 12, 640, 314
    sheet = Image.new("RGB", (w, len(states) * h + (len(states) - 1) * gap), (24, 24, 24))
    for i, st in enumerate(states):
        sheet.paste(skin.page("OSC", st).resize((w, h), Image.LANCZOS), (0, i * (h + gap)))
    path = os.path.join(out, "popover.png")
    sheet.save(path, optimize=True)
    if "--keep" in sys.argv:          # full size, to look at closely
        for name, st in zip(("browse", "keys", "voice"), states):
            skin.page("OSC", st).save(os.path.join(WORK, "popover-%s.png" % name))
    print(path)


# The animation: (seconds, script for that stretch, commands split by ';'). Each stretch is cut into frames at FPS; a
# "turn" moves a control steadily over the stretch, as a hand on a Q-Link does.
ANIM = [
    (0.6, "pick osc_type Classic"),
    (1.6, "turn osc_p1 0.5 1.0"),
    (1.2, "turn osc_p3 0.5 0.05"),
    (0.8, "pick osc_type Sine"),
    (1.4, "turn osc_p1 0.5 0.9"),
    (0.8, "pick osc_type FM2"),
    (1.4, "turn osc_p1 0.0 0.7"),
    (0.8, "pick osc_type Wavetable; pick wt Sine To Sawtooth HQ; set osc_p1 0"),
    (2.0, "turn osc_p1 0.0 1.0"),
    (1.2, "pick osc_type String"),
    (0.8, "pick osc_type Classic"),
]


# popover.gif: the pop-over over the OSC page, step by step (the MOD corner's storyboard, an orange caption bar)
WHEEL_STEP = 0.25           # s between data wheel clicks
BROWSE_TYPE = "Keys"        # the TYPE picked (another than --patch's own, so the list changes)


def sel(key, n):
    """option n of an option list, set as MPC sends it (pick would step through the options before it: on the
    browser's rows each one moves the selection)"""
    return "set %s %.6f" % (key, n / (len(panel.options(key)) - 1))


def browse_rows(patch):
    """the TYPE list as the pop-over opens on the patch: which row BROWSE_TYPE is on"""
    st = popover_states(patch)[0]
    order = sp.param_order()
    rows = [st.display[order.index("pbt_%d" % r)] for r in range(1, gen_params.PB_ROWS + 1)]
    if BROWSE_TYPE not in rows:
        sys.exit("browse: no %s among the types shown when the pop-over opens on %s: %s" % (BROWSE_TYPE, patch, rows))
    return rows.index(BROWSE_TYPE) + 1


def popover_story(patch=PAGES_PATCH):
    t = browse_rows(patch)
    tap = lambda k: ["tap " + k]
    keys = [("opt", "kb_key", gen_params.KB_KEYS.index(ch.upper())) for ch in STORY_SEARCH]
    return "OSC", "popover.gif", ["pick patch " + patch, "tap patch_load", "wait"], [
        ("The OSC page, %s loaded. The orange triangle top left is VOICE / PATCH." % patch, [("hold", 2.0)]),
        ("1  Tap it: the patch browser opens on the loaded patch's source and type",
         [("tap", "vp_open", tap("vp_open")), ("hold", 2.2)]),
        ("2  Tap a type: PATCHES lists that source's %s; TYPE has the data wheel (framed)" % BROWSE_TYPE,
         [("tap", ("row", "t", t), tap("pbt_tap_%d" % t)), ("hold", 2.0)]),
        ("3  Tap a patch: it loads a moment later, with its macros",
         [("tap", ("row", "p", 2), tap("pbp_tap_2")), ("hold", 2.2)]),
        ("4  The data wheel steps through the list; only where it stops loads",
         [("wheel", "pb_nav", 9, WHEEL_STEP), ("hold", 2.4)]),
        ("5  SOURCE All: the %s of every source, each source in a box" % BROWSE_TYPE,
         [("tap", ("row", "s", 1), tap("pbs_tap_1")), ("hold", 2.6)]),
        ("6  Tap SEARCH: the keyboard. The list follows the typing",
         [("tap", "pb_find_open", tap("pb_find_open")), ("hold", 1.0)] +
         [("tap", k, [sel("kb_key", k[2] + 1), "run 10", "set kb_key 0"]) for k in keys] + [("hold", 1.6)]),
        ("7  DONE: the patches found, grouped by source",
         [("tap", ("opt", "kb_key", gen_params.KB_KEYS.index("DONE")),
           [sel("kb_key", gen_params.KB_KEYS.index("DONE") + 1), "run 10", "set kb_key 0"]), ("hold", 2.6)]),
        ("8  REVERT: back to the sound before the browsing", [("tap", "vp_revert", tap("vp_revert")), ("hold", 2.0)]),
        ("9  VOICE: the scenes, Scene Mode, Play Mode, Portamento, Bend...",
         [("tap", ("opt", "vp_page", 1), [sel("vp_page", 1)]), ("hold", 2.4)]),
        ("10  CLOSE, or the triangle: back to the page", [("tap", "vp_close", tap("vp_close")), ("hold", 1.6)]),
    ]


def anim_script():
    """the shot_host script for ANIM: a snap per frame, the blocks between them from the frame times"""
    lines = ["wait", "on 48 90", "run 200"]
    t, blocks, frame = 0.0, 0, 0
    for secs, step in ANIM:
        words = step.split()
        n = max(1, int(round(secs * FPS)))
        if words[0] != "turn":
            lines += [c.strip() for c in step.split(";")]
        for k in range(n):
            if words[0] == "turn":
                key, a, b = words[1], float(words[2]), float(words[3])
                lines.append("set %s %.6f" % (key, a + (b - a) * (k + 1) / n))
            t += 1.0 / FPS
            due = int(round(t / BLOCK_S))
            lines.append("run %d" % (due - blocks))
            blocks = due
            lines.append("snap f%04d" % frame)
            frame += 1
    return "\n".join(lines) + "\n"


def do_anim(skin, out, keep=False):
    states = run_script(anim_script())
    fdir = os.path.join(WORK, "frames")
    shutil.rmtree(fdir, ignore_errors=True)
    os.makedirs(fdir)
    for i, st in enumerate(states):
        skin.page("OSC", st).save(os.path.join(fdir, "f%04d.png" % i), compress_level=1)
    path = os.path.join(out, "waveform.gif")
    # one palette for the whole film (the skin has few colours), no dithering: flat areas stay flat
    subprocess.check_call(["ffmpeg", "-loglevel", "error", "-y", "-framerate", str(FPS), "-i",
                           os.path.join(fdir, "f%04d.png"), "-vf",
                           "split[a][b];[a]palettegen=max_colors=128:stats_mode=full[p];"
                           "[b][p]paletteuse=dither=none:diff_mode=rectangle", "-loop", "0", path])
    if not keep:
        shutil.rmtree(fdir)
    print("%s (%d frames, %.1f s, %d kB)" % (path, len(states), len(states) / FPS, os.path.getsize(path) // 1024))


# ------------------------------------------------------------------------------------------------ the MOD corner, step by step
# A storyboard: steps of (caption, what happens). What happens: ("hold", s) the page as it is for s seconds; ("tap", where,
# lines) a finger on `where` (a marker), then the lines (shot_host), the marker held a moment pressed; ("turn", where,
# key, a, b, s) a control turned from a to b (normalized) over s seconds with the finger on it. `where`: a control's key
# on the page, "tri" (the MOD triangle), ("src", name) (a source's cell in the open list).
MOD_FPS = 12
CAPTION_H = 64
TAP_PRE, TAP_POST = 0.5, 0.35      # the finger: on the spot before the tap, pressed after it


def osc_story():
    t, page = 0, "OSC"
    return page, "mod-pick.gif", [], [
        ("The OSC page. The orange triangle in the top right corner is the MOD corner.", [("hold", 2.0)]),
        ("1  Tap the triangle: every modulation source opens", [("tap", "tri", open_list(t)), ("hold", 1.6)]),
        ("2  Pick a source, LFO 1: every control it can modulate gets a blue plate",
         [("tap", ("src", "LFO 1"), pick_source(t, "LFO 1")), ("hold", 2.4)]),
        ("3  Tap a control: Pitch is modulated by LFO 1, at 25 %", [("tap", "osc_pitch", tap_plate("osc_pitch")),
                                                                     ("hold", 1.6)]),
        ("4  DEPTH sets how much, and which way (below 0: the opposite)",
         [("turn", "mod_depth", "mod_depth", 0.625, 0.8, 1.6), ("hold", 1.0)]),
        ("5  Tap more controls to route the same source to them", [("tap", "osc_p1", tap_plate("osc_p1")),
                                                                   ("hold", 1.6)]),
        ("6  DONE: a blue dot marks every modulated control", [("tap", "mod_done", press("mod_done")), ("hold", 2.4)]),
    ]


def filter_story():
    t, page = 2, "FILTER"
    before = (["pick f1_type LP 24 dB", "pick f2_type HP 12 dB", "set f1_cutoff 0.55", "set f1_res 0.35"] +
              route(t, "LFO 1", [("f1_cutoff", 0.4), ("f1_res", 0.2), ("f2_cutoff", 0.3)]) +
              route(0, "LFO 1", [("osc_pitch", 0.05)]))
    return page, "mod-edit.gif", before, [
        ("The FILTER page: the blue dots mark the controls already modulated", [("hold", 2.0)]),
        ("1  Open the sources: a blue dot on LFO 1 says it modulates something on this page",
         [("tap", "tri", open_list(t)), ("hold", 2.0)]),
        ("2  Pick LFO 1 again: its targets have green dots", [("tap", ("src", "LFO 1"), pick_source(t, "LFO 1")),
                                                               ("hold", 1.8)]),
        ("3  Tap one to select it: a green frame, and DEPTH and CLEAR act on it",
         [("tap", "f1_cutoff", tap_plate("f1_cutoff")), ("hold", 1.6)]),
        ("4  Turn DEPTH below 0: the cutoff now goes down as LFO 1 goes up",
         [("turn", "mod_depth", "mod_depth", 0.7, 0.3, 1.6), ("hold", 1.0)]),
        ("5  Select Resonance, and CLEAR removes its routing", [("tap", "f1_res", tap_plate("f1_res")), ("hold", 0.6),
                                                                ("tap", "mod_clear", press("mod_clear")), ("hold", 1.4)]),
        ("6  CL.ALL counts LFO 1's routings and asks: on this page, or on all pages?",
         [("tap", "mod_clear_all", press("mod_clear_all")), ("hold", 2.2)]),
        ("7  THIS PAGE removes those on FILTER; the one on OSC stays",
         [("tap", "mod_clear_here", press("mod_clear_here")), ("hold", 1.8)]),
        ("8  DONE. (The Force's UNDO takes back each of these taps.)", [("tap", "mod_done", press("mod_done")),
                                                                        ("hold", 2.2)]),
    ]


def where_xy(t, where):
    """the page px a finger goes to"""
    if isinstance(where, tuple) and where[0] == "row":       # ("row", list, n): a row of the pop-over's browser
        cx0, cw, _ = panel.VP_COLS[where[1]]
        return cx0 + cw / 2, panel.VP_ROW_Y + (where[2] - 1) * panel.VP_ROW_P + panel.VP_ROW_H / 2
    if isinstance(where, tuple) and where[0] == "opt":       # ("opt", key, i): option i of a seg on the page
        c = next(c for c in panel.controls(t) if c["key"] == where[1] and c.get("rects"))
        x, y, w, h = c["rects"][where[2]]
        return x + w / 2, y + h / 2
    if where == "tri":
        c = next(c for c in panel.controls(t) if c.get("tri"))
    elif isinstance(where, tuple) and where[0] == "src":
        x, y, w, h = panel_art.mod_list_rects()[1][src_number(where[1]) - 1]
        return x + w / 2, y + h / 2
    else:
        c = next(c for c in panel.controls(t) if c["key"] == where)
    x, y, w, h = panel.touch_box(c)
    if c.get("tri"):
        return x + w * 0.68, y + h * 0.32       # the triangle's own part of its box
    return x + w / 2, y + h / 2


def story_script(story):
    """the shot_host script, a snap per frame, and per frame (caption, finger: None or (x, y, pressed))"""
    page, _, before, steps = story
    t = panel.TABS.index(page)
    lines = ["wait"] + before + ["run 300"]
    frames = []
    clock = {"t": 0.0, "blocks": 0}

    def frame(caption, finger):
        clock["t"] += 1.0 / MOD_FPS
        due = int(round(clock["t"] / BLOCK_S))
        lines.append("run %d" % max(1, due - clock["blocks"]))
        clock["blocks"] = max(due, clock["blocks"] + 1)
        lines.append("snap f%04d" % len(frames))
        frames.append((caption, finger))

    for caption, acts in steps:
        for act in acts:
            if act[0] == "hold":
                for _ in range(int(round(act[1] * MOD_FPS))):
                    frame(caption, None)
            elif act[0] == "tap":
                x, y = where_xy(t, act[1])
                for _ in range(int(round(TAP_PRE * MOD_FPS))):
                    frame(caption, (x, y, False))
                lines.extend(l for l in act[2] if not l.startswith("run "))
                for _ in range(int(round(TAP_POST * MOD_FPS))):
                    frame(caption, (x, y, True))
            elif act[0] == "wheel":                   # ("wheel", key, clicks, s): the data wheel on pb_nav, a click
                _, key, clicks, secs = act             # (+0.01) s apart (no finger: the wheel is beside the screen)
                for _ in range(clicks):
                    clock["nav"] = clock.get("nav", 0.5) + 0.01
                    lines.append("set %s %.6f" % (key, clock["nav"]))
                    clock["clicks"] = clock.get("clicks", 0) + 1
                    for _ in range(max(1, int(round(secs * MOD_FPS)))):
                        frame(caption, ("wheel", clock["clicks"]))
            elif act[0] == "turn":
                _, w, key, a, b, secs = act
                x, y = where_xy(t, w)
                n = int(round(secs * MOD_FPS))
                for k in range(n):
                    lines.append("set %s %.6f" % (key, a + (b - a) * (k + 1) / n))
                    frame(caption, (x, y, True))
    return "\n".join(lines) + "\n", frames


def finger(img, x, y, pressed):
    """where the finger is: a ring (on the spot), filled (pressed)"""
    r = 30
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse((x - r, y - r, x + r, y + r), fill=(255, 255, 255, 120 if pressed else 50),
              outline=(255, 255, 255, 255), width=5)
    d.ellipse((x - r - 3, y - r - 3, x + r + 3, y + r + 3), outline=(17, 17, 17, 200), width=2)
    return Image.alpha_composite(img.convert("RGBA"), layer).convert("RGB")


def with_caption(img, caption, colour=panel.MOD_BLUE):
    out = Image.new("RGB", (img.size[0], img.size[1] + CAPTION_H), (0x16, 0x16, 0x16))
    out.paste(img, (0, 0))
    d = ImageDraw.Draw(out)
    f = ImageFont.truetype(panel_art.FONT, 32)
    d.rectangle((0, img.size[1], img.size[0], img.size[1] + 2), fill=colour)
    d.text((24, img.size[1] + CAPTION_H / 2 + 1), caption, font=f, fill=(255, 255, 255), anchor="lm")
    return out


def wheel_mark(img, n):
    """the data wheel turning (it is beside the screen): a ring with a notch, moved a step each click, bottom right"""
    cx, cy, r = img.size[0] - 70, img.size[1] - 70, 44
    layer = Image.new("RGBA", img.size, (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.ellipse((cx - r - 6, cy - r - 6, cx + r + 6, cy + r + 6), fill=(17, 17, 17, 220))
    d.ellipse((cx - r, cy - r, cx + r, cy + r), outline=(255, 255, 255, 255), width=6)
    a = math.radians(-90 + 30 * n)
    d.ellipse((cx + 0.62 * r * math.cos(a) - 8, cy + 0.62 * r * math.sin(a) - 8,
               cx + 0.62 * r * math.cos(a) + 8, cy + 0.62 * r * math.sin(a) + 8), fill=(255, 255, 255, 255))
    return Image.alpha_composite(img.convert("RGBA"), layer).convert("RGB")


def do_mod(skin, out, keep=False):
    for story in (osc_story(), filter_story()):
        do_story(skin, out, story, keep)


def do_story(skin, out, story, keep=False, colour=panel.MOD_BLUE):
    """a storyboard (osc_story...) rendered as a GIF in out, with a caption bar of colour"""
    page, name = story[0], story[1]
    script, frames = story_script(story)
    states = run_script(script)
    assert len(states) == len(frames), (len(states), len(frames))
    fdir = os.path.join(WORK, "frames_" + name.split(".")[0])
    shutil.rmtree(fdir, ignore_errors=True)
    os.makedirs(fdir)
    for i, (st, (caption, fing)) in enumerate(zip(states, frames)):
        img = skin.page(page, st)
        if fing and fing[0] == "wheel":
            img = wheel_mark(img, fing[1])
        elif fing:
            img = finger(img, *fing)
        with_caption(img, caption, colour).save(os.path.join(fdir, "f%04d.png" % i), compress_level=1)
    path = os.path.join(out, name)
    subprocess.check_call(["ffmpeg", "-loglevel", "error", "-y", "-framerate", str(MOD_FPS), "-i",
                           os.path.join(fdir, "f%04d.png"), "-vf",
                           "split[a][b];[a]palettegen=max_colors=128:stats_mode=full[p];"
                           "[b][p]paletteuse=dither=none:diff_mode=rectangle", "-loop", "0", path])
    if not keep:
        shutil.rmtree(fdir)
    print("%s (%d frames, %.1f s, %d kB)" % (path, len(frames), len(frames) / MOD_FPS, os.path.getsize(path) // 1024))


def main():
    args = sys.argv[1:]
    out = os.path.join(ROOT, "docs", "img")
    if "--out" in args:
        i = args.index("--out")
        out = args[i + 1]
        del args[i:i + 2]
    patch = PAGES_PATCH
    if "--patch" in args:
        i = args.index("--patch")
        patch = args[i + 1]
        del args[i:i + 2]
    keep = "--keep" in args
    what = [a for a in args if not a.startswith("--")] or ["all"]
    if "all" in what:
        what = ["osc", "pages", "popover", "browse", "anim", "mod", "check"]
    if not os.path.exists(os.path.join(sp.SKIN, "TUI.json")):
        sys.exit("no skin: ./build.sh --skin-only first")
    build_driver()
    skin = Skin()
    os.makedirs(out, exist_ok=True)
    if "osc" in what:
        do_osc(skin, out)
    if "pages" in what:
        do_pages(skin, out, patch)
    if "popover" in what:
        os.makedirs(WORK, exist_ok=True)
        do_popover(skin, out, patch)
    if "browse" in what:
        os.makedirs(WORK, exist_ok=True)
        do_story(skin, out, popover_story(patch), keep, panel_art.ORANGE)
    if "anim" in what:
        do_anim(skin, out, keep)
    if "mod" in what:
        do_mod(skin, out, keep)
    if "check" in what:
        do_check(skin)


if __name__ == "__main__":
    main()
