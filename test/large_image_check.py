"""Foreground image limits. Run on Windows with Pillow and 2 GiB of free RAM."""
import io
import struct
import subprocess
import tempfile
from pathlib import Path

from PIL import Image


root = Path(__file__).resolve().parents[1]
exe = root / "build/Release/ViewerTest.exe"


def run(mode, path):
    print(mode, path.name, flush=True)
    subprocess.run([exe, mode, path], check=True, cwd=root, timeout=90)


def still_gif(path, width, height, x, y):
    # The image intersects the 1:1 crop in --zoom-check. Its logical screen
    # would take hundreds of MiB or even exceed a single WIC pixel buffer.
    part = Image.new("P", (1500, 900), 1)
    part.putpalette([15, 26, 44, 215, 127, 62] + [0] * 762)
    f = io.BytesIO()
    part.save(f, "GIF", optimize=False)
    data = bytearray(f.getvalue())
    struct.pack_into("<HH", data, 6, width, height)
    start = 13 + (3 << ((data[10] & 7) + 1))
    assert data[start] == 0x2C
    struct.pack_into("<HH", data, start + 1, x, y)
    path.write_bytes(data)


def padded_webp(path):
    # A real WebP with a trailing unknown RIFF chunk. Extend the file
    # without materializing a 512 MiB Python buffer.
    f = io.BytesIO()
    Image.new("RGB", (1400, 900), "#387bc4").save(f, "WEBP", lossless=True)
    padding = 512 << 20
    data = bytearray(f.getvalue()) + struct.pack("<4sI", b"JUNK", padding)
    struct.pack_into("<I", data, 4, len(data) + padding - 8)
    with path.open("wb") as out:
        out.write(data)
        out.truncate(len(data) + padding)


with tempfile.TemporaryDirectory(dir=root / "build") as work:
    folder = Path(work)
    still_gif(folder / "offset.gif", 16000, 10000, 5500, 6100)
    still_gif(folder / "huge.gif", 50000, 40000, 17800, 25000)
    Image.new("L", (16000, 10000), 157).save(folder / "large.jpg")
    padded_webp(folder / "large.webp")
    run("--zoom-check", folder)
    run("--large-still", folder / "offset.gif")
