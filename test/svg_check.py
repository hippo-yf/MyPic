"""Create SVG fixtures in the build directory and exercise MyPic's real viewer and archive loaders."""
import base64
import io
import os
import subprocess
import tempfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from PIL import Image


root = Path(__file__).resolve().parents[1]
exe = root / "build/Release/ViewerTest.exe"


def run(mode, path):
    result = subprocess.run([exe, mode, path], stdout=subprocess.PIPE, timeout=60, encoding="utf-8")
    print(mode, path.name, result.stdout, flush=True)
    result.check_returncode()
    return result.stdout.splitlines()


def svg(contents, size='viewBox="0 0 24 12"'):
    return f'<svg xmlns="http://www.w3.org/2000/svg" {size}>{contents}</svg>'


def check(path):
    lines = run("--design-check", path)
    assert len(lines) == len(expected)
    for line in lines:
        name, kind, w, h, *samples = line.split()
        width, height, pixels = expected[name]
        assert kind == "svg" and (int(w), int(h)) == (width, height), line
        assert len(samples) == 8 and max(abs(int(v) - target) for v, target in zip(samples, pixels)) <= 3, line
    run("--zoom-check", path)
    run("--preload-check", path)


with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    folder = Path(tmp) / "矢量图"
    folder.mkdir()
    img = io.BytesIO()
    Image.new("RGBA", (8, 4), (0, 255, 0, 255)).save(img, format="PNG")
    payload = base64.b64encode(img.getvalue()).decode("ascii")
    local = Path(tmp) / "outside.png"
    local.write_bytes(img.getvalue())
    redblue = [255, 0, 0, 255, 0, 0, 255, 255]
    paths = '<path fill="red" d="M0 0h12v12H0z"/><path fill="#00f" d="M12 0h12v12H12z"/>'
    examples = {
        "01.svg": svg(paths),
        "02.SVG": "\ufeff" + svg('<g transform="translate(10 8)">' + paths + '</g>',
                                 'width="2400" height="1200" viewBox="10 8 24 12"'),
        "03.svg": svg('<style>.mark{fill:red} #second{fill:blue}</style>'
                      '<defs><rect id="block" width="12" height="12"/></defs>'
                      '<use href="#block" class="mark"/><use href="#block" id="second" x="12"/>'),
        "04.svg": svg('<circle cx="6" cy="6" r="5" fill="red" fill-opacity=".5"/>'),
        "05.svg": svg('<defs><linearGradient id="paint"><stop stop-color="#f00"/>'
                      '<stop offset="1" stop-color="#00f"/></linearGradient></defs>'
                      '<rect width="24" height="12" fill="url(#paint)"/>',
                      'width="2in" height="1in" viewBox="0 0 24 12"'),
        "06.svg": svg(f'<image width="12" height="12" href="data:image/png;base64,{payload}"/>'
                      f'<image x="12" width="12" height="12" href="{local.as_posix()}"/>'),
        "07.svg": svg('<rect width="24" height="12" fill="#000"/>'
                      '<text x="2" y="10.5" font-family="Arial" font-size="12" fill="white">H</text>'),
        "08.svg": svg(paths, 'width="100%" height="100%" viewBox="0 0 24 12"'),
        "09.svg": svg(paths).encode("utf-16"),
        "10.svg": b"\xfe\xff" + svg(paths).encode("utf-16-be"),
        "11.svg": svg('<defs><clipPath id="half"><rect width="12" height="12"/></clipPath></defs>'
                      '<g clip-path="url(#half)">' + paths + '</g>'),
    }
    expected = {
        "01.svg": (24, 12, redblue),
        "02.SVG": (2400, 1200, redblue),
        "03.svg": (24, 12, redblue),
        "04.svg": (24, 12, [128, 0, 0, 128, 0, 0, 0, 0]),
        "05.svg": (192, 96, [191, 0, 64, 255, 63, 0, 192, 255]),
        "06.svg": (24, 12, [0, 255, 0, 255, 0, 0, 0, 0]),
        "07.svg": (24, 12, [255, 255, 255, 255, 0, 0, 0, 255]),
        "08.svg": (24, 12, redblue),
        "09.svg": (24, 12, redblue),
        "10.svg": (24, 12, redblue),
        "11.svg": (24, 12, [255, 0, 0, 255, 0, 0, 0, 0]),
    }
    if (Path(os.environ["WINDIR"]) / "Fonts/msyh.ttc").exists():
        examples["12.svg"] = svg('<text x="14" y="9" font-family="Arial" font-size="12" fill="red">中</text>')
        expected["12.svg"] = (24, 12, [0, 0, 0, 0, 255, 0, 0, 255])
    archive = Path(tmp) / "vectors.zip"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
        for name, data in examples.items():
            (folder / name).write_bytes(data.encode("utf-8") if isinstance(data, str) else data)
            z.writestr("插图/" + name, data)
    check(folder)
    check(archive)
    run("--archive-check", archive)
    broken = Path(tmp) / "broken.zip"
    for data in ("not XML", "<svg><rect>", svg("<g>" * 300 + paths + "</g>" * 300),
                 svg("", 'width="0" height="0"')):
        with ZipFile(broken, "w") as z:
            z.writestr("0.svg", data)
            z.writestr("1.svg", examples["01.svg"])
        run("--archive-error", broken)
    print("SVG checks passed")
