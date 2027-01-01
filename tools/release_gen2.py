#!/usr/bin/env python3
"""mpc-vst-plugins' release.py writes INSTALL.md for Gen 1. Run this before packaging the Gen 2 (aarch64) zip:
    python3 tools/release_gen2.py third_party/mpc-vst-plugins"""
import os
import sys

p = os.path.join(sys.argv[1], "tools", "release.py")
s = open(p).read()
for a, b in (
    ("- A first-generation MPC OS standalone device (32-bit ARM, like the Force, MPC Live / Live II, One, X and Key 61).\n"
     "  The installer refuses anything else. Newer models are untested.",
     "- A Gen 2 MPC OS standalone device (64-bit: MPC Live III, XL, One G2, Key 37 G2). The installer refuses anything else;\n"
     "  the Force and the other Gen 1 models take the armv7 zip. There is no /sdcard on Gen 2: add `-t <your Synths folder>` to the\n"
     "  install line, for example `/nvme/Synths` (Live III) or `/storage/Synths` (One G2)."),
    ('<VALUE name="pluginList-arm">', '<VALUE name="pluginList-arm-64bit">'),
    ("If there is no `pluginList-arm` value", "If there is no `pluginList-arm-64bit` value"),
):
    assert a in s, "release.py changed: %r" % a[:60]
    s = s.replace(a, b)
open(p, "w").write(s)
print("release.py: INSTALL.md is now for Gen 2")
