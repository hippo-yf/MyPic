"""Exercise oversized animation previews and playback. Requires Pillow with WebP."""
import io
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path
from zipfile import ZipFile

from PIL import Image, ImageDraw, ImageSequence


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


def large_webp(path, partial):
    # Reuse encoded bitstreams so creating this 540 MiB test never needs to
    # hold the entire expanded movie in memory, even on the reference side.
    def chunk(tag, data):
        return tag + struct.pack("<I", len(data)) + data + bytes(len(data) % 2)

    def u24(value):
        return value.to_bytes(3, "little")

    def image(size, rgba):
        out = io.BytesIO()
        Image.new("RGBA", size, rgba).save(out, format="WEBP", lossless=True)
        payload = out.getvalue()[12:]
        assert payload[:4] == b"VP8L"
        return payload

    w, h = 2048, 1152
    full = [image((w, h), color) for color in ("#8f3549", "#286788", "#f3b125")]
    overlay = image((128, 120), (20, 220, 46, 152))
    data = bytearray(b"WEBP")
    data += chunk(b"VP8X", bytes([0x12 if partial else 0x02, 0, 0, 0]) + u24(w - 1) + u24(h - 1))
    data += chunk(b"ANIM", bytes(6))
    for i in range(60):
        if partial and i % 12:
            x, y, fw, fh = i * 9, i * 4, 128, 120
            payload, flags = overlay, int(i % 3 == 0)
        else:
            x, y, fw, fh = 0, 0, w, h
            payload, flags = full[(i + i // 12) % 3], 2
        header = b"".join(u24(n) for n in (x, y, fw - 1, fh - 1, 40 + i % 3))
        data += chunk(b"ANMF", header + bytes([flags]) + payload)
    path.write_bytes(chunk(b"RIFF", data))


def large_gif(path, partial):
    # Encode one patch at a time. Reusing its GIF image block avoids building
    # a 540 MiB list of expanded frames just to generate the fixture.
    w, h = 2048, 1152
    palette = [0, 0, 0, 236, 81, 22, 20, 211, 120, 66, 132, 244] + [0] * 756

    def block(size, color, hole=False):
        image = Image.new("P", size, color)
        image.putpalette(palette)
        if hole:
            ImageDraw.Draw(image).rectangle((16, 8, 46, 80), fill=0)
        data = io.BytesIO()
        image.save(data, format="GIF", optimize=False)
        raw = data.getvalue()
        start = 13 + (3 << ((raw[10] & 7) + 1))
        assert raw[start] == 0x2C and raw[-1] == 0x3B
        return raw[start:-1]

    full = [block((w, h), i) for i in (1, 2, 3)]
    patches = [block((176, 108), i, True) for i in (1, 2, 3)]
    data = bytearray(b"GIF89a" + struct.pack("<HHBBB", w, h, 0xF7, 0, 0) + bytes(palette))
    data += b"\x21\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00"
    for i in range(60):
        local = partial and i % 19 != 10 and i != 30
        disposal = (1, 3, 3, 2, 1)[i % 5] if local else 1
        if partial and i == 29:
            disposal = 2
        if partial and i == 30:
            # Temporarily cover the cleared canvas, then restore it.
            disposal = 3
        flags = (disposal << 2) | int(local)
        data += b"\x21\xf9\x04" + struct.pack("<BHBB", flags, 4 + i % 3, 0, 0)
        if i % 7 == 0:
            data += b"\x21\xfe\x04note\x03gif\x00"
        part = bytearray((patches if local else full)[i % 3])
        if i % 4 == 1:
            # A local palette swaps the red and green indices.
            part[9] |= 0x87
            part[10:10] = bytes(palette[:3] + palette[6:9] + palette[3:6] + palette[9:])
        if local:
            struct.pack_into("<HH", part, 1, 50 + i * 29, 62 + i * 13)
        data += part
    path.write_bytes(data + b"\x3b")
    # Independent reference for every output pixel, including transparent
    # regions. Only delay and checksum are written out, never the frame list.
    with Image.open(path) as decoded, path.with_suffix(".ref").open("w") as ref:
        assert decoded.n_frames == 60
        for frame in ImageSequence.Iterator(decoded):
            pixels = frame.convert("RGBA").tobytes("raw", "BGRA")
            print(frame.info["duration"], zlib.adler32(pixels), file=ref)


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp)
    (folder / "1.png").write_bytes((root / "artwork/viewer.png").read_bytes())
    for partial in (False, True):
        path = folder / ("subrect.webp" if partial else "independent.webp")
        large_webp(path, partial)
        run("--cover-check", path)
        run("--webp-stream", path)
        path = path.with_suffix(".gif")
        large_gif(path, partial)
        run("--cover-check", path)
        lines = run("--gif-stream", path)
        growth = next(line for line in lines if line.startswith("GIF peak commit growth"))
        # Retaining indexed bitmaps after warmup would cost another 88 MiB.
        assert int(growth.split()[-1]) < 48 << 20, growth
    run("--preload-check", folder)
    images = [path for path in folder.iterdir() if path.suffix != ".ref"]
    archive = folder / "streams.zip"
    with ZipFile(archive, "w") as z:
        for path in images:
            z.write(path, path.name)
    run("--preload-check", archive)


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp)
    frames = [Image.new("RGB", (300, 200), color) for color in
              ("#dc3020", "#32c094", "#2244cc", "#cd77bb", "#aa8833")]
    for name in ("01.gif", "02.webp"):
        frames[0].save(folder / name, save_all=True, append_images=frames[1:], lossless=True,
                       duration=[80, 120, 200, 60, 100], loop=0)
    frames[0].save(folder / "03.png")
    run("--playback", folder)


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

    # Compare every pixel, including two restore-previous frames after a
    # restore-background, against an independent GIF compositor.
    for i, modes in enumerate(([1, 2, 3, 3, 1], [3, 1, 3, 2, 1], [1, 1, 1, 1, 1])):
        frames = []
        for x in range(5):
            frame = Image.new("P", (80, 48))
            frame.putpalette([0, 0, 0, 230, 20, 10, 50, 220, 70] + [0] * 759)
            ImageDraw.Draw(frame).rectangle((x * 12, 8, x * 12 + 24, 32), fill=1 + x % 2)
            frames.append(frame)
        path = folder / f"dispose-{i}.gif"
        frames[0].save(path, save_all=True, append_images=frames[1:], duration=100,
                       disposal=modes, transparency=0, optimize=False)
        with Image.open(path) as decoded:
            assert decoded.n_frames == len(frames)
            pixels = b"".join(f.convert("RGBA").tobytes("raw", "BGRA") for f in ImageSequence.Iterator(decoded))
        path.with_suffix(".bgra").write_bytes(pixels)
        run("--gif-check", path)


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
