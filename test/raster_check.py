"""Compare JPEG previews to full-resolution tiles. Uses only generated inputs."""
import random
import subprocess
import tempfile
from pathlib import Path

from PIL import Image


root = Path(__file__).resolve().parents[1]
exe = root / "build/Release/ViewerTest.exe"
with tempfile.TemporaryDirectory(dir=root / "build") as work:
    folder = Path(work)
    # The high frequencies expose detail lost by downsampling a JPEG to
    # quarter size before generating a slightly smaller window preview.
    noise = random.Random(27).randbytes(450 * 300 * 3)
    sample = Image.frombytes("RGB", (450, 300), noise).resize((2700, 1800))
    exif = Image.Exif()
    exif[274] = 6
    sample.save(folder / "rotate.jpeg", exif=exif)
    sample.convert("L").save(folder / "mono.jFIF")
    sample.convert("CMYK").save(folder / "cmyk.jpe", format="JPEG")
    sample.save(folder / "color.png")
    # Over 32 MiB, to exercise the streaming fallback.
    Image.new("RGB", (4100, 3000), "#729cbb").save(folder / "large.bmp")
    for mode in ("--zoom-check", "--preload-check"):
        subprocess.run([exe, mode, folder], check=True, cwd=root, timeout=90)
