"""Measure actual 7-Zip extraction calls while navigating a synthetic comic."""
import os
import random
import shutil
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path

from PIL import Image


root = Path(__file__).resolve().parents[1]
viewer = root / "build/Release/ViewerTest.exe"
seven = shutil.which("7z") or Path(os.environ["ProgramFiles"]) / "7-Zip/7z.exe"


def walk(archive):
    rows = subprocess.check_output([viewer, "--archive-walk", archive], cwd=root, timeout=90, text=True)
    print(archive.name, rows, flush=True)
    return [dict((k, int(v)) for k, v in (p.split("=") for p in line.split()[1:]))
            for line in rows.splitlines()]


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp)
    rng = random.Random(17)
    for page in range(40):
        image = Image.frombytes("L", (256, 192), rng.randbytes(256 * 192)).convert("RGB")
        image.putpixel((0, 0), (page, 40, 60))
        image.save(folder / f"{page:02}.bmp")

    # Give the last neighbour a bad CRC while leaving the header and
    # compressed payload readable. The healthy page must still be available.
    broken = folder / "broken-neighbour.7z"
    subprocess.run([seven, "a", "-t7z", "-ms=on", "-mhc=off", broken, "00.bmp", "01.bmp", "02.bmp"],
                   cwd=folder, check=True, timeout=60, stdout=subprocess.DEVNULL)
    data = bytearray(broken.read_bytes())
    header = 32 + struct.unpack_from("<Q", data, 12)[0]
    crc = zlib.crc32((folder / "02.bmp").read_bytes())
    data[data.index(struct.pack("<I", crc), header)] ^= 1
    struct.pack_into("<I", data, 28, zlib.crc32(data[header:]))
    struct.pack_into("<I", data, 8, zlib.crc32(data[12:32]))
    broken.write_bytes(data)
    subprocess.run([viewer, "--archive-fallback", broken], cwd=root, check=True, timeout=30)

    for name, solid in (("solid.cb7", "on"), ("blocks.7z", "4f"), ("normal.7z", "off"),
                        ("natural.7z", "on")):
        if name == "natural.7z":
            # Lexical storage order differs from natural page order.
            for page in range(10):
                (folder / f"{page:02}.bmp").rename(folder / f"{page}.bmp")
        archive = folder / name
        subprocess.run([seven, "a", "-t7z", "-m0=lzma2:d=1m", "-ms=" + solid, archive, "*.bmp"],
                       cwd=folder, check=True, timeout=60, stdout=subprocess.DEVNULL)
        forward, reverse, revisit = walk(archive)
        if solid == "off":
            assert [row["calls"] for row in (forward, reverse, revisit)] == [33, 48, 63]
            assert revisit["visited"] == 63 and revisit["cache"] == 0
            continue
        assert 0 < forward["cache"] <= 128 << 20
        assert forward["calls"] == reverse["calls"] == revisit["calls"]
        assert forward["bytes"] == reverse["bytes"] == revisit["bytes"]
        if name == "blocks.7z":
            assert forward["calls"] == 10
        elif name == "solid.cb7":
            assert forward["calls"] <= 6 and forward["visited"] < 130
