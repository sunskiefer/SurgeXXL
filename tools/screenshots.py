#!/usr/bin/env python3
"""The README's pictures, rendered from the plugin itself: no Force needed, so they follow every change to the pages.

    python3 tools/screenshots.py [all|osc|pages|anim|check]... [--out DIR] [--keep] [--rebuild] [--patch NAME]
                                                                                     (after ./build.sh --skin-only)

The plugin (wrapper and engine, test/shot_host.c, built for this machine with the offline tests) is driven by a script,
as MPC would drive it: a patch loaded, controls turned, notes played. At each moment it reports what MPC would show:
every parameter's value (where a knob or slider stands, which button is lit, each waveform column) and its display
text. tools/skin_preview.py draws that with the skin's own pictures and Titillium at MPC's scale; the parts MPC draws
around the plugin (the track and plugin bar above, the page tabs below) come from a real capture of a Force.

  osc     docs/img/osc.png: the OSC page (1280x628, the catalog's shape), in the state of the capture, and
          docs/img/osc-force.png: the same in the Force's frame, the mockup of the capture (check compares the two)
  pages   docs/img/pages.png: the eight pages (2 x 4, half size), with a factory patch loaded
  anim    docs/img/waveform.gif: the OSC page while its controls turn, the live waveform redrawn as on the device
  check   the OSC page rendered in the capture's state against the capture itself: the share of identical pixels, and
          a picture of the differences (build/screenshots/check_diff.png)

What a rendering can't show: how often MPC repaints (on the device the waveform may arrive in fewer, larger steps), and
the plugin's timing on the Force: the line under the waveform shows the capture's figures (DEVICE_TIMING), not this
machine's. The pictures are mockups and are labelled as such in the README.
"""
import json
import os
import platform
import re
import shutil
import subprocess
import sys

from PIL import Image, ImageChops

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import panel  # noqa: E402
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
    state = run_script(PAGES_STATE.format(patch=patch) + "snap pages\n")[0]
    gap, w, h = 12, 640, 314
    sheet = Image.new("RGB", (2 * w + gap, 4 * h + 3 * gap), (24, 24, 24))
    for i, name in enumerate(panel.TABS):
        page = skin.page(name, state).resize((w, h), Image.LANCZOS)
        sheet.paste(page, ((i % 2) * (w + gap), (i // 2) * (h + gap)))
    path = os.path.join(out, "pages.png")
    sheet.save(path, optimize=True)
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
        what = ["osc", "pages", "anim", "check"]
    if not os.path.exists(os.path.join(sp.SKIN, "TUI.json")):
        sys.exit("no skin: ./build.sh --skin-only first")
    build_driver()
    skin = Skin()
    os.makedirs(out, exist_ok=True)
    if "osc" in what:
        do_osc(skin, out)
    if "pages" in what:
        do_pages(skin, out, patch)
    if "anim" in what:
        do_anim(skin, out, keep)
    if "check" in what:
        do_check(skin)


if __name__ == "__main__":
    main()
