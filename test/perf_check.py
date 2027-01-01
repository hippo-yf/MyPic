"""Run each isolated ViewerTest on identical synthetic inputs. Requires Pillow."""
import random
import subprocess
import sys
import tempfile
from pathlib import Path

from PIL import Image


def fixtures(folder):
    for n in range(24):
        album = folder / "scan" / f"album-{n}"
        album.mkdir(parents=True)
        for i in range(96):
            ext = "JPG" if i % 3 else "txt"
            (album / f"photo-{i}.{ext}").touch()
    noise = random.Random(42).randbytes(1008 * 756 * 3)
    Image.frombytes("RGB", (1008, 756), noise).resize((4032, 3024)).save(folder / "photo.jpg", quality=90)
    frames = [Image.new("RGB", (1280, 720), (10 + i * 16, 40, 210)) for i in range(12)]
    frames[0].save(folder / "animation.gif", save_all=True, append_images=frames[1:], duration=100, loop=0)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    executables = sys.argv[1:] or [root / "build/Release/ViewerTest.exe"]
    with tempfile.TemporaryDirectory(dir=root / "build") as work:
        fixtures(Path(work))
        for exe in executables:
            print(exe, flush=True)
            subprocess.run([exe, "--benchmark", work], cwd=root, check=True, timeout=120)
