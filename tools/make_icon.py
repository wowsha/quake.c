#!/usr/bin/env python3
"""Draws the app icon and writes platform/icon.h and platform/icon.ico (needs Pillow)."""
from pathlib import Path
from PIL import Image

# 16x16: a "q" and a "c" on a dark tile
ART = """
..############..
.##############.
################
################
###oooo##ooooo##
##oooooo#oooooo#
##oo##oo#oo#####
##oo##oo#oo#####
##oo##oo#oo#####
##oooooo#oooooo#
###ooooo##ooooo#
######oo########
######oo########
######oo########
.##############.
..############..
""".split()
COLOURS = {".": (0, 0, 0, 0), "#": (43, 31, 23, 255), "o": (232, 134, 44, 255)}

art = Image.new("RGBA", (16, 16))
art.putdata([COLOURS[c] for row in ART for c in row])
big = lambda n: art.resize((n, n), Image.NEAREST)
out = Path(__file__).resolve().parent.parent / "platform"

data = getattr(Image.Image, "get_flattened_data", None) or Image.Image.getdata
pixels = [(a << 24) | (r << 16) | (g << 8) | b for r, g, b, a in data(big(64))]
rows = "".join("    " + ", ".join(f"0x{p:08x}" for p in pixels[i:i + 8]) + ",\n" for i in range(0, len(pixels), 8))
(out / "icon.h").write_text("/* Window icon, 0xAARRGGBB. Made by tools/make_icon.py. */\n"
                            "#define ICON_SIZE 64\n"
                            f"static const unsigned int icon_pixels[ICON_SIZE * ICON_SIZE] = {{\n{rows}}};\n")
sizes = [16, 32, 48, 64, 256]
big(256).save(out / "icon.ico", sizes=[(n, n) for n in sizes], append_images=[big(n) for n in sizes[:-1]])
big(256).save(out / "icon.png")
