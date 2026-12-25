#!/usr/bin/env python3
"""Times the software renderer playing the demos and reports frames per second.

    python tests/bench.py --exe build/quake-headless --data testdata
"""
import argparse, os, re, sys, tempfile
from common import Engine

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--data", required=True)
ap.add_argument("--min-fps", type=float, default=20, help="fail below this: a catastrophe, not normal jitter")
opt = ap.parse_args()

e = Engine(opt.exe, opt.data, tempfile.mkdtemp(prefix="quakec-bench-"))
rows, slow = [], False
for width, height in ((640, 480), (1280, 720), (1920, 1080)):
    for demo in ("demo1", "demo2"):   # demo3 is recorded in a newer protocol
        code, out = e.run("-benchmark", "+vid_width", str(width), "+vid_height", str(height),
                          "+r_pixelsize", "1", "+timedemo", demo, frames=50000, timeout=600)
        found = re.search(r"(\d+) frames, [\d.]+ seconds: ([\d.]+) fps", out)
        if code != 0 or not found:
            sys.exit(f"{demo} did not finish:\n{out}")
        fps = float(found[2])
        slow |= fps < opt.min_fps
        rows.append(f"| {demo} | {width}x{height} | {found[1]} | {fps:.0f} | {1000 / fps:.2f} |")

table = "\n".join(["### Software renderer, one thread", "",
                   "| demo | size | frames | fps | ms per frame |", "|---|---|---|---|---|", *rows])
print(table)
if os.environ.get("GITHUB_STEP_SUMMARY"):
    with open(os.environ["GITHUB_STEP_SUMMARY"], "a") as f:
        f.write(table + "\n")
sys.exit(1 if slow else 0)
