#!/usr/bin/env python3
"""Runs the windowless engine against real game data and damaged files.

    python tests/run.py --exe build/quake-headless --data testdata [--quick]
"""
import argparse, random, shutil, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from common import Engine, playable_maps, read_from_paks

ap = argparse.ArgumentParser()
ap.add_argument("--exe", required=True)
ap.add_argument("--data", required=True)
ap.add_argument("--quick", action="store_true", help="a few maps and no damaged files")
ap.add_argument("--seed", type=int, default=1)
opt = ap.parse_args()

tmp = Path(tempfile.mkdtemp(prefix="quakec-test-"))
failures = []


def engine(name):
    return Engine(opt.exe, opt.data, tmp / name)


def check(name, ok, output=""):
    print(("ok   " if ok else "FAIL ") + name, flush=True)
    if not ok:
        failures.append(name)
        print("\n".join("     | " + line for line in output.splitlines()[-25:]))


def waits(n):
    return ["+wait"] * n


def colours(tga):
    body = tga.read_bytes()[18:]
    return len({body[i:i + 3] for i in range(0, len(body), 3 * 97)})


# -- starting up ---------------------------------------------------------------
code, out = engine("version").run("-version")
check("reports its version", code == 0 and out.startswith("quake.c "), out)

(tmp / "empty").mkdir(parents=True)
code, out = engine("nodata").run(basedir=tmp / "empty", frames=5)
check("explains missing data", code == 1 and "pak0.pak" in out, out)


# -- every level loads, runs and draws something --------------------------------
def load_map(name):
    e = engine("map-" + name)
    shot = e.home / "shot.tga"
    code, out = e.run("-screenshot", str(shot), "+map", name, frames=90)
    ok = code == 0 and "Error:" not in out and shot.exists() and colours(shot) > 20
    return name, ok, out


maps = playable_maps(opt.data)
if opt.quick:
    maps = [m for m in ("start", "lq_e1m1", "lq_e2m1") if m in maps]
check("found levels in the data", len(maps) >= 3, str(maps))
with ThreadPoolExecutor(4) as pool:
    for name, ok, out in pool.map(load_map, maps):
        check("level " + name, ok, out)

# -- playing --------------------------------------------------------------------
e = engine("demo")
for demo in ("demo1", "demo2"):
    code, out = e.run("-benchmark", "+timedemo", demo, frames=50000)
    check("plays " + demo, code == 0 and " fps" in out and "Error:" not in out, out)

code, out = engine("newer-demo").run("+playdemo", "demo3", *waits(20), "+echo", "carried", "on", frames=60)
check("turns down a demo from a newer engine", code == 0 and "isn't supported" in out and "Error:" not in out, out)

e = engine("save")
code, out = e.run("+map", "start", *waits(20), "+save", "slot", *waits(5), frames=60)
saved = list(e.home.rglob("slot.sav"))
check("saves a game", code == 0 and len(saved) == 1, out)
code, out = e.run("+load", "slot", *waits(20), "+save", "again", *waits(5), frames=80)
check("loads it again", code == 0 and "Error:" not in out and len(list(e.home.rglob("again.sav"))) == 1, out)

e = engine("autosave")
code, out = e.run("+map", "start", *waits(60), frames=90)
check("autosaves a new level", code == 0 and len(list(e.home.rglob("auto.sav"))) == 1, out)
code, out = e.run("+load", "auto", *waits(20), "+save", "from-auto", *waits(5), frames=80)
check("loads the autosave", code == 0 and len(list(e.home.rglob("from-auto.sav"))) == 1, out)
e = engine("autosave-off")
code, out = e.run("+autosave", "0", "+map", "start", *waits(60), frames=90)
check("leaves autosaving off when told", code == 0 and not list(e.home.rglob("auto.sav")), out)

e = engine("cheats")
code, out = e.run("+map", "start", *waits(10), "+god", "+noclip", "+give", "7", "+give", "h", "200",
                  *waits(10), "+kill", *waits(30), "+restart", *waits(10), "+changelevel", maps[-1], *waits(10),
                  frames=150)
check("console commands, death, restart and level change", code == 0 and "Error:" not in out, out)

e = engine("config")
code, out = e.run("+fov", "105", "+scr_hudstyle", "0", *waits(3), "+quit")
config = list(e.home.rglob("config.cfg"))
text = config[0].read_text() if config else ""
check("remembers settings", code == 0 and '"105"' in text and "scr_hudstyle" in text, out + text)

code, out = engine("menus").run(
    "+map", "start", *waits(10), "+togglemenu", *waits(3), "+menu_options", *waits(3), "+menu_keys",
    *waits(3), "+menu_load", *waits(3), "+menu_save", *waits(3), "+menu_touch", *waits(3), "+menu_quit", *waits(3),
    "+toggleconsole", *waits(3), frames=80)
check("menus and console draw", code == 0 and "Error:" not in out, out)


# -- damaged files: an error message is fine, a crash or a hang is not -----------
def damage(data, rng):
    b = bytearray(data)
    kind = rng.randrange(4)
    if kind == 0:                                   # cut short
        del b[rng.randrange(len(b)):]
    elif kind == 1:                                 # loose bytes anywhere
        for _ in range(rng.randrange(1, 40)):
            b[rng.randrange(len(b))] = rng.randrange(256)
    else:                                           # wild numbers, often in the header
        for _ in range(rng.randrange(1, 6)):
            at = rng.randrange(max(1, min(len(b), 200 if kind == 2 else len(b)) - 4))
            b[at:at + 4] = rng.choice([b"\xff\xff\xff\xff", b"\xff\xff\xff\x7f", b"\0\0\0\x80",
                                       bytes(rng.randrange(256) for _ in range(4))])
    return bytes(b)


def fuzz(job):
    what, target, original, args, number = job
    rng = random.Random(f"{opt.seed}-{what}-{number}")
    e = engine(f"fuzz-{what}-{number}")
    mod = e.home / "base" / "fz"
    (mod / target).parent.mkdir(parents=True)
    (mod / target).write_bytes(damage(original, rng))
    (e.home / "base" / "id1").mkdir()
    for pak in (Path(opt.data) / "id1").glob("*.pak"):
        link = e.home / "base" / "id1" / pak.name
        try:
            link.symlink_to(pak.resolve())
        except OSError:
            shutil.copy(pak, link)
    code, out = e.run("-game", "fz", *args, basedir=e.home / "base", frames=60, timeout=90)
    ok = code in (0, 1)
    if ok:
        shutil.rmtree(e.home)
    return f"damaged {what} #{number}", ok, f"exit {code}\n{out}"


if not opt.quick:
    real_map = read_from_paks(opt.data, "maps/start.bsp")
    play = ["+map", "start", *waits(20), "+impulse", "9", "+attack", *waits(20)]
    targets = [
        ("level", "maps/start.bsp", real_map, play, 60),
        ("game logic", "progs.dat", read_from_paks(opt.data, "progs.dat"), play, 40),
        ("model", "progs/player.mdl", read_from_paks(opt.data, "progs/player.mdl"), play, 25),
        ("demo", "bad.dem", read_from_paks(opt.data, "demo1.dem")[:60000], ["+playdemo", "bad"], 40),
    ]
    if saved:
        targets.append(("save", "bad.sav", saved[0].read_bytes(), ["+load", "bad", *waits(20)], 40))
    jobs = [(w, t, o, a, n) for w, t, o, a, count in targets for n in range(count)]
    bad = 0
    with ThreadPoolExecutor(4) as pool:
        for name, ok, out in pool.map(fuzz, jobs):
            if not ok:
                bad += 1
                check(name, False, out)
    check(f"{len(jobs)} damaged files handled without crashing", bad == 0)

print(f"\n{len(failures)} failed" if failures else "\nall tests passed")
sys.exit(1 if failures else 0)
