"""Run the Windows archive smoke tests using only tracked artwork."""
import os
import subprocess
import warnings
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

root = Path(__file__).resolve().parents[1]
exe = root / "build/Release/ViewerTest.exe"
folder = root / "build/archive-check"
folder.mkdir(parents=True, exist_ok=True)
broken = folder / "broken.zip"
broken.write_bytes(b"invalid zip")
env = dict(os.environ, TEMP=str(broken), TMP=str(broken))


def run(mode, path):
    result = subprocess.run([exe, mode, path], check=True, env=env, stdout=subprocess.PIPE,
                            encoding="utf-8", timeout=60)
    print(path.name, result.stdout)
    return result.stdout.splitlines()


for ext in ("zip", "cbz"):
    archive = folder / f"图片.{ext}"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
        z.write(root / "artwork/viewer.png", "相册/10.png")
        z.write(root / "artwork/screenshot.png", "相册/2.png")
        z.writestr("相册/说明.txt", "ignore")
    rows = run("--archive-check", archive)
    assert [row.split()[0].replace(chr(92), "/") for row in rows[:-1]] == ["相册/2.png", "相册/10.png"]
    run("--zoom-check", archive)

duplicate = folder / "duplicate.zip"
with ZipFile(duplicate, "w") as z, warnings.catch_warnings():
    warnings.filterwarnings("ignore", message="Duplicate name")
    for name in ("viewer.png", "screenshot.png"):
        z.write(root / "artwork" / name, "image.png")
rows = run("--archive-check", duplicate)
assert len(rows) == 3 and rows[0] != rows[1]
empty = folder / "empty.zip"
with ZipFile(empty, "w") as z:
    z.writestr("note.txt", "no images")
mixed = folder / "broken-first.zip"
with ZipFile(mixed, "w") as z:
    z.writestr("1.jpg", b"invalid jpeg")
    z.write(root / "artwork/viewer.png", "2.png")
for path in (empty, broken, mixed):
    run("--archive-error", path)
