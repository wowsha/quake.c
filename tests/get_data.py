#!/usr/bin/env python3
"""Fetches LibreQuake, free game data to test with, into DIR/id1."""
import hashlib, io, sys, urllib.request, zipfile
from pathlib import Path

URL = "https://github.com/lavenderdotpet/LibreQuake/releases/download/v0.09-beta/full.zip"
SHA256 = "623e463b35811216244f9ba15e0c45abc1765288650b5e3d36a899b35e4bcf3d"

out = Path(sys.argv[1]) / "id1"
if not (out / "pak1.pak").exists():
    blob = urllib.request.urlopen(URL, timeout=300).read()
    if hashlib.sha256(blob).hexdigest() != SHA256:
        sys.exit("downloaded file does not match the expected checksum")
    out.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(io.BytesIO(blob)) as z:
        for name in ("pak0.pak", "pak1.pak"):
            (out / name).write_bytes(z.read("full/id1/" + name))
print("data ready in", out)
