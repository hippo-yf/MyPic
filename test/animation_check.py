"""Exercise oversized animation previews and playback. Requires Pillow with WebP."""
import struct
import subprocess
import tempfile
from pathlib import Path
from zipfile import ZipFile

from PIL import Image, ImageDraw


root = Path(__file__).resolve().parents[1]
exe = root / "build/Release/ViewerTest.exe"


def offset_first_frame(path):
    """Enlarge the canvas and place the first frame at (400, 300)."""
    data = bytearray(path.read_bytes())
    if path.suffix == ".gif":
        struct.pack_into("<HH", data, 6, 3200, 2000)
        # Skip the logical screen, global palette and any extension blocks.
        i = 13 + (3 << ((data[10] & 7) + 1) if data[10] & 128 else 0)
        while data[i] == 0x21:
            i += 2
            while data[i]:
                i += 1 + data[i]
            i += 1
        assert data[i] == 0x2C
        struct.pack_into("<HH", data, i + 1, 400, 300)
    else:
        # VP8X stores size minus one. ANMF stores coordinates in two-pixel units.
        i = data.index(b"VP8X") + 12
        data[i:i + 6] = (3199).to_bytes(3, "little") + (1999).to_bytes(3, "little")
        i = data.index(b"ANMF") + 8
        data[i:i + 6] = (200).to_bytes(3, "little") + (150).to_bytes(3, "little")
    path.write_bytes(data)


def make_frames(size):
    for i in range(4):
        frame = Image.new("RGBA", size, (240, 80, 10, 255))
        draw = ImageDraw.Draw(frame)
        draw.rectangle((50, 50, 300, 350), fill=(0, 0, 0, 0))
        draw.rectangle((400 + 40 * i, 180, 430 + 40 * i, 400), fill=(0, 20, 130, 255))
        yield frame


def run(mode, path):
    print(path.name, flush=True)
    result = subprocess.run([exe, mode, path], timeout=60, check=True, stdout=subprocess.PIPE, text=True)
    print(result.stdout, end="", flush=True)
    return result.stdout.splitlines()


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp)
    # The second frame exposes the background cleared by the first frame.
    first = Image.new("P", (200, 140), 1)
    first.putpalette([8, 53, 127, 180, 130, 40] + [0] * 762)
    second = first.copy()
    ImageDraw.Draw(second).rectangle((50, 10, 100, 120), fill=0)
    first.save(folder / "2.gif", save_all=True, append_images=[second], disposal=[2, 1],
               transparency=0, optimize=False, duration=120, loop=0)
    data = bytearray((folder / "2.gif").read_bytes())
    # Disable only the first frame's transparency flag to restore opaque blue.
    data[data.index(b"\x21\xf9\x04") + 3] &= 0xfe
    (folder / "1.gif").write_bytes(data)
    # The preload test starts at 1.gif, then visits 2.gif and wraps to 1.gif.
    transparent, opaque = run("--preload-check", folder)
    assert " alpha " in transparent and " alpha " not in opaque


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp)
    # Start with a still to make the first animation a prefetch target too.
    (folder / "1.png").write_bytes((root / "artwork/viewer.png").read_bytes())
    for name, size in (("full", (3200, 2000)), ("offset", (800, 500))):
        first, *rest = make_frames(size)
        for ext, opts in (("gif", {"disposal": [3, 2, 1, 1]}), ("webp", {"lossless": True})):
            image = folder / f"{name}.{ext}"
            first.save(image, save_all=True, append_images=rest, duration=150, loop=0, **opts)
            if name == "offset":
                offset_first_frame(image)
            run("--cover-check", image)
    run("--preload-check", folder)
    archive = folder / "animations.zip"
    images = list(folder.iterdir())
    with ZipFile(archive, "w") as z:
        for image in images:
            z.write(image, image.name)
    run("--preload-check", archive)
