#!/usr/bin/env python3
"""SurgeXXL Audio Send: draw the page's captions and help text onto the background the framework made (gen_vst.py runs
this with the skin folder). Barlow Condensed SemiBold, sizes per mpc-vst-plugins docs/LEGIBILITY.md (drawn px)."""
import os
import sys
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONT = os.path.join(HERE, "..", "art", "fonts", "BarlowCondensed-SemiBold.ttf")
Y = 86                       # layout y of the page's top
INK, DIM, ACCENT, LINE = (255, 255, 255), (207, 207, 207), (242, 154, 46), (90, 90, 90)


def main(skin):
    path = os.path.join(skin, "Plugin Skins", "sh_bg_0.png")
    im = Image.open(path).convert("RGBA")
    d = ImageDraw.Draw(im)
    f = lambda px: ImageFont.truetype(FONT, px)

    def text(x, y, s, px, colour=INK, anchor="ls"):
        d.text((x, y - Y), s, font=f(px), fill=colour, anchor=anchor)

    text(40, 150, "SURGEXXL AUDIO SEND", 40, ACCENT)
    d.line((40, 168 - Y, 1240, 168 - Y), fill=LINE, width=2)
    text(150, 236, "SEND LEVEL", 28, DIM, "ms")
    text(410, 236, "TRACK OUTPUT", 28, DIM, "ms")
    text(590, 212, "LINK", 28, DIM)
    text(590, 388, "INPUT LEVEL", 28, DIM)
    d.line((40, 560 - Y, 1240, 560 - Y), fill=LINE, width=2)
    text(40, 604, "Put this on the track whose audio SurgeXXL should hear. In SurgeXXL, use the", 27, DIM)
    text(40, 640, "Audio In oscillator, or the Vocoder, Ring Modulator or Audio Input effect.", 27, DIM)
    im.save(path)


if __name__ == "__main__":
    main(sys.argv[1])
