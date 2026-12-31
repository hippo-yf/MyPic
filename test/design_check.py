"""Generate small design documents and verify previews without Adobe software. Requires Pillow."""
import base64
import io
import struct
import subprocess
import tempfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from PIL import Image


root = Path(__file__).resolve().parents[1]
exe = root / "build/Release/ViewerTest.exe"


def section(data):
    return struct.pack(">I", len(data)) + data


def resource(code, body):
    return struct.pack(">4sH2x", b"8BIM", code) + section(body) + b"\0" * (len(body) % 2)


def preview(fmt):
    im = Image.new("RGB", (160, 100), "red")
    im.paste("blue", (80, 0, 160, 100))
    data = io.BytesIO()
    im.save(data, fmt)
    return data.getvalue()


jpeg = preview("JPEG")
thumb = resource(1036, struct.pack(">6I2H", 1, 160, 100, 480, 48000, len(jpeg), 24, 1) + jpeg)
missing = resource(1057, struct.pack(">IB3I", 1, 0, 0, 0, 1))


def psd(planes, mode=3, depth=8, rle=False, resources=b"", alpha=False):
    w, h = 1408, 896
    header = struct.pack(">4sH6xHIIHH", b"8BPS", 1, len(planes), h, w, depth, mode)
    layers = section(struct.pack(">h", -1)) + section(b"") if alpha else b""
    if alpha and depth == 16:
        layers = section(b"") + section(b"") + b"8BIMMt16" + section(b"")
    data = header + section(b"") + section(resources) + section(layers)
    sizes, rows = bytearray(), bytearray()
    for left, right in planes:
        row = bytes([left]) * (w // 2) + bytes([right]) * (w // 2)
        if depth == 16:
            row = b"".join(bytes([v, 0]) for v in row)
        if rle:
            # Mix a literal packet, a no-op, and repeat packets.
            packed = bytearray([63]) + row[:64] + b"\x80"
            for i in range(64, len(row), 64):
                assert row[i:i + 64] == row[i:i + 1] * 64
                packed.extend((193, row[i]))
            row = packed
            sizes.extend(struct.pack(">H", len(row)) * h)
        rows.extend(row * h)
    return data + struct.pack(">H", int(rle)) + sizes + rows


def pdf(scale=1):
    # Two artboards, with a green second page to catch wrong page selection.
    pages = b"<< /Type /Pages /Count 2 /Kids [3 0 R 4 0 R] /MediaBox [0 0 %d %d] >>" % (400 * scale, 250 * scale)
    objects = [b"<< /Type /Catalog /Pages 2 0 R >>", pages]
    for i in (5, 6):
        objects.append(b"<< /Type /Page /Parent 2 0 R /Resources << >> /Contents %d 0 R >>" % i)
    for drawing in (b"1 0 0 rg 0 0 200 250 re f 0 0 1 rg 200 0 200 250 re f", b"0 1 0 rg 0 0 400 250 re f"):
        drawing = b"%d 0 0 %d 0 0 cm " % (scale, scale) + drawing
        objects.append(b"<< /Length %d >>\nstream\n%s\nendstream" % (len(drawing), drawing))
    data = bytearray(b"%PDF-1.4\n")
    entries = bytearray(b"0000000000 65535 f \n")
    for i, obj in enumerate(objects, 1):
        entries.extend(b"%010d 00000 n \n" % len(data))
        data.extend(b"%d 0 obj\n%s\nendobj\n" % (i, obj))
    xref = len(data)
    data.extend(b"xref\n0 7\n" + entries + b"trailer\n<< /Size 7 /Root 1 0 R >>\n")
    data.extend(b"startxref\n%d\n%%%%EOF\n" % xref)
    return data


def run(mode, path):
    print(mode, path.name, flush=True)
    result = subprocess.run([exe, mode, path], stdout=subprocess.PIPE, encoding="utf-8", timeout=60)
    print(result.stdout, end="", flush=True)
    result.check_returncode()
    return result.stdout.splitlines()


def check_images(path, expected):
    result = run("--design-check", path)
    assert len(result) == len(expected)
    for line in result:
        filename, kind, width, height, *samples = line.split()
        src, size, pixels = expected[filename]
        assert (kind, int(width), int(height)) == (src, *size), filename
        assert len(samples) == 8 and max(abs(int(a) - b) for a, b in zip(samples, pixels)) <= 3, filename
    run("--zoom-check", path)
    run("--preload-check", path)


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp) / "预览"
    folder.mkdir()
    rgb = [(255, 0), (0, 0), (0, 255)]
    tiff = preview("TIFF")
    xmp = b"<xmpGImg:image>" + base64.encodebytes(jpeg).replace(b"\n", b"&#xA;") + b"</xmpGImg:image>"
    files = {
        "01.psd": psd(rgb, resources=thumb),
        "02.AI": pdf(),
        "03.PSD": psd(rgb, rle=True),
        "04.psd": psd(rgb, depth=16),
        "05.psd": psd([(88, 202)], mode=1),
        "06.psd": psd(rgb + [(255, 255)], mode=4),
        "07.psd": psd([(255, 255), (127, 255), (127, 255), (128, 0)], alpha=True),
        "08.psd": psd(rgb, resources=thumb + missing),
        "09.ai": b"%!PS-Adobe-3.0\n" + xmp,
        "10.ai": struct.pack("<4s16xIIH", b"\xc5\xd0\xd3\xc6", 30, len(tiff), 65535) + tiff,
        "11.psd": psd(rgb, resources=thumb)[:-4000],
        "12.psd": psd([(255, 255), (127, 255), (127, 255), (128, 0)], depth=16, alpha=True),
        "13.ai": pdf(scale=4),
        "14.psd": psd(rgb + [(0, 0)]),  # A selection channel must not make the image transparent.
    }
    colors = [255, 0, 0, 255, 0, 0, 255, 255]
    expected = {name: ("merged", (1408, 896), colors) for name in files}
    expected["02.AI"] = ("page", (1600, 1000), colors)
    expected["05.psd"] = ("merged", (1408, 896), [88, 88, 88, 255, 202, 202, 202, 255])
    expected["07.psd"] = ("merged", (1408, 896), [128, 0, 0, 128, 0, 0, 0, 0])
    expected["12.psd"] = expected["07.psd"]
    expected["13.ai"] = ("page", (6400, 4000), colors)
    for name in ("08.psd", "09.ai", "10.ai", "11.psd"):
        expected[name] = ("thumb", (160, 100), colors)
    archive = Path(tmp) / "design.zip"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
        for name, data in files.items():
            (folder / name).write_bytes(data)
            z.writestr("设计稿/" + name, data)
    check_images(folder, expected)
    check_images(archive, expected)
    run("--archive-check", archive)
    bad_rle = bytearray(files["03.PSD"])
    bad_rle[40:42] = b"\0\x01"
    # A placed JPEG is not a document preview. Fail cleanly and prefetch the next image.
    for name, data in [("0.ai", b"%!PS-Adobe-3.0\n" + jpeg), ("0.psd", bad_rle),
                       ("0.psd", b"8BPS\x00\x01"), ("0.ai", b"%PDF-1.4\nbroken")]:
        broken = Path(tmp) / "broken.zip"
        with ZipFile(broken, "w", compression=ZIP_DEFLATED) as z:
            z.writestr(name, data)
            z.writestr("1.ai", files["02.AI"])
        run("--archive-error", broken)
    print("Design preview checks passed")
