"""Shared by the engine tests and the benchmark."""
import os, struct, subprocess
from pathlib import Path


class Engine:
    def __init__(self, exe, data, home):
        self.exe, self.data, self.home = Path(exe).resolve(), Path(data).resolve(), Path(home).resolve()
        self.home.mkdir(parents=True, exist_ok=True)

    def run(self, *args, frames=None, basedir=None, timeout=180):
        cmd = [str(self.exe), "-basedir", str(basedir or self.data), "-nosound", "-noupdate"]
        if frames:
            cmd += ["-frames", str(frames)]
        env = dict(os.environ, QUAKEC_HOME=str(self.home),
                   ASAN_OPTIONS="exitcode=99:detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1:exitcode=99")
        try:
            p = subprocess.run(cmd + list(args), env=env, cwd=self.home, timeout=timeout,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        except subprocess.TimeoutExpired:
            return None, "timed out"
        return p.returncode, p.stdout.decode("latin-1")


def pak_files(path):
    """name -> (offset, length) for every file in a pak"""
    with open(path, "rb") as f:
        _, ofs, size = struct.unpack("<4sii", f.read(12))
        f.seek(ofs)
        table = f.read(size)
    out = {}
    for i in range(0, size, 64):
        name, at, length = struct.unpack("<56sii", table[i:i + 64])
        out[name.split(b"\0")[0].decode("latin-1")] = (at, length)
    return out


def read_from_paks(data, name):
    for pak in sorted((Path(data) / "id1").glob("*.pak"), reverse=True):
        files = pak_files(pak)
        if name in files:
            at, length = files[name]
            with open(pak, "rb") as f:
                f.seek(at)
                return f.read(length)
    raise KeyError(name)


def playable_maps(data):
    """Every level in the paks this engine reads (BSP version 29)."""
    maps = {}
    for pak in sorted((Path(data) / "id1").glob("*.pak")):
        with open(pak, "rb") as f:
            for name, (at, _) in pak_files(pak).items():
                if name.startswith("maps/") and name.endswith(".bsp") and not name.startswith("maps/b_"):
                    f.seek(at)
                    if f.read(4) == struct.pack("<i", 29):
                        maps[name[5:-4]] = True
    return sorted(maps)
