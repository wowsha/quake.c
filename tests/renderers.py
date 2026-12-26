#!/usr/bin/env python3
"""Draws the same views with the software renderer and with the hardware ones
given, and fails if they look different. Needs a display (and, for them, the
graphics to run on): python3 tests/renderers.py --exe quake --data dir metal gl
"""
import argparse, subprocess, sys, tempfile
from pathlib import Path


def picture(path):
    """the pixels of an uncompressed TGA, and its size"""
    raw = Path(path).read_bytes()
    w, h = raw[12] | raw[13] << 8, raw[14] | raw[15] << 8
    return raw[18:18 + w * h * 3], w, h


def coarse(path, cells=32):
    """average colours of a grid, so single pixels and dithering don't count"""
    data, w, h = picture(path)
    sums = [[0, 0] for _ in range(cells * cells * 3)]
    for y in range(0, h, 2):
        for x in range(0, w, 2):
            cell = (y * cells // h) * cells + x * cells // w
            for c in range(3):
                s = sums[cell * 3 + c]
                s[0] += data[(y * w + x) * 3 + c]
                s[1] += 1
    return [a / n for a, n in sums]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--data", required=True)
    ap.add_argument("renderers", nargs="+", choices=["gl", "metal"])
    args = ap.parse_args()
    failed = False
    with tempfile.TemporaryDirectory() as tmp:
        for level in ("start", "lq_e1m1", "lq_e1m3"):
            shots = {}
            for name in ["soft"] + args.renderers:
                shot = Path(tmp) / f"{level}-{name}.tga"
                out = subprocess.run(
                    [str(Path(args.exe).resolve()), "-basedir", str(Path(args.data).resolve()),
                     "-" + name, "-window", "-nosound", "-noupdate", "-frames", "90",
                     "-screenshot", str(shot), "+map", level],
                    capture_output=True, text=True, errors="replace", timeout=120,
                    env={**__import__("os").environ, "QUAKEC_HOME": tmp})
                if out.returncode or "isn't available" in out.stdout or "There is no map" in out.stdout or not shot.exists():
                    print(out.stdout[-3000:], out.stderr[-3000:])
                    sys.exit(f"{level}: could not draw with {name}")
                shots[name] = coarse(shot)
            for name in args.renderers:
                diff = sum(abs(a - b) for a, b in zip(shots["soft"], shots[name])) / len(shots[name])
                light = sum(shots[name]) / len(shots[name])
                ok = diff < 8 and light > 4
                failed |= not ok
                print(f"{level}: {name} differs from software by {diff:.2f} of 255, "
                      f"brightness {light:.1f}: {'ok' if ok else 'FAILED'}")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
