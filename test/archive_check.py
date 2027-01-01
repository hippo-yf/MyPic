"""Run the Windows archive smoke tests using only tracked artwork."""
import bz2
import gzip
import io
import lzma
import os
import struct
import subprocess
import tarfile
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


mixed_folder = folder / "mixed-folder"
(mixed_folder / "sub").mkdir(parents=True, exist_ok=True)
image = root / "artwork/viewer.png"
(mixed_folder / "local.png").write_bytes(image.read_bytes())
(mixed_folder / "bad.zip").write_bytes(b"invalid")
for path in (mixed_folder / "book.zip", mixed_folder / "sub/book.cbz"):
    with ZipFile(path, "w", compression=ZIP_DEFLATED) as z:
        for name in ("album/deep/3.png", "album/2.png", "cover.png"):
            z.write(image, name)
run("--mixed-folders", mixed_folder)

for ext in ("zip", "cbz"):
    archive = folder / f"图片.{ext}"
    with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
        z.write(root / "artwork/viewer.png", "相册/10.png")
        z.write(root / "artwork/screenshot.png", "相册/2.png")
        z.writestr("相册/说明.txt", "ignore")
    rows = run("--archive-check", archive)
    assert [row.split()[0].replace(chr(92), "/") for row in rows[:-1]] == ["相册/2.png", "相册/10.png"]
    run("--zoom-check", archive)


def make_tar(items):
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tar:
        for name, data in items:
            info = tarfile.TarInfo(name)
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


png = image.read_bytes()
screen = (root / "artwork/screenshot.png").read_bytes()
album = make_tar([("./相册/10.png", png), ("./相册/2.png", screen), ("./说明.txt", b"ignore")])
for suffix, pack in (("tar", bytes), ("TAR.GZ", gzip.compress), ("tgz", gzip.compress),
                     ("tar.xz", lzma.compress), ("txz", lzma.compress), ("tar.bz2", bz2.compress),
                     ("tbz", bz2.compress), ("tbz2", bz2.compress), ("tar.zip", None)):
    archive = folder / f"图片.{suffix}"
    if pack:
        archive.write_bytes(pack(album))
    else:
        with ZipFile(archive, "w", compression=ZIP_DEFLATED) as z:
            z.writestr("note.txt", "ignore")
            z.writestr("outer/相册.TAR", album)
    rows = run("--archive-check", archive)
    assert [row.split()[0].replace(chr(92), "/") for row in rows[:-1]] == ["相册/2.png", "相册/10.png"]
    if suffix in ("tar", "TAR.GZ", "tar.xz", "tar.zip"):
        run("--zoom-check", archive)

# Newer Windows builds include bsdtar with Zstandard and 7z writers.
bsdtar = Path(os.environ["SystemRoot"]) / "System32/tar.exe"
if bsdtar.exists():
    inner = folder / "album.tar"
    inner.write_bytes(album)
    for suffix, option, base, names in (
            ("tar.zst", "--zstd", image.parent, ["screenshot.png", "viewer.png"]),
            ("tar.7z", "--format=7zip", folder, [inner.name])):
        archive = folder / f"album.{suffix}"
        result = subprocess.run([bsdtar, "-c", option, "-f", archive, "-C", base, *names], timeout=30)
        if result.returncode:
            print("Skipping unsupported bsdtar writer", option)
            continue
        assert len(run("--archive-check", archive)) == 3
        if suffix == "tar.zst":
            alias = folder / "album.tzst"
            alias.write_bytes(archive.read_bytes())
            assert len(run("--archive-check", alias)) == 3

for suffix, pack in (("gz", gzip.compress), ("xz", lzma.compress), ("bz2", bz2.compress)):
    archive = folder / f"single.png.{suffix}"
    archive.write_bytes(pack(png))
    rows = run("--archive-check", archive)
    assert len(rows) == 2 and rows[0].startswith("single.png ")

tar_folder = folder / "mixed-tar"
(tar_folder / "sub").mkdir(parents=True, exist_ok=True)
(tar_folder / "local.png").write_bytes(png)
(tar_folder / "book.tar.gz").write_bytes(gzip.compress(make_tar([
    ("./album/deep/3.png", png), ("./album/2.png", png), ("./cover.png", png)])))
(tar_folder / "bad.tar.xz").write_bytes(b"invalid")
(tar_folder / "sub/book.cbz").write_bytes((mixed_folder / "sub/book.cbz").read_bytes())
run("--mixed-folders", tar_folder)

duplicate_tar = folder / "duplicate.tar.xz"
duplicate_tar.write_bytes(lzma.compress(make_tar([("image.png", png), ("image.png", screen)])))
rows = run("--archive-check", duplicate_tar)
assert len(rows) == 3 and rows[0] != rows[1]
links = folder / "links.tar.gz"
with tarfile.open(links, "w:gz") as tar:
    for name, kind in (("0.png", tarfile.SYMTYPE), ("1.png", tarfile.LNKTYPE)):
        info = tarfile.TarInfo(name)
        info.type = kind
        info.linkname = "2.png"
        tar.addfile(info)
    tar.add(image, "./2.png")
    tar.add(root / "artwork/screenshot.png", "./10.png")
rows = run("--archive-check", links)
assert [row.split()[0] for row in rows[:-1]] == ["2.png", "10.png"]

for name, data in (("invalid.tar", b"broken"), ("bad-inner.tar.gz", gzip.compress(b"no tar")),
                   ("truncated.tar.xz", lzma.compress(album)[:-12]), ("empty.tar", make_tar([]))):
    bad = folder / name
    bad.write_bytes(data)
    run("--archive-error", bad)

# Exercise the advertised-size guard without allocating a 512 MiB fixture.
oversize = folder / "oversize.tar.zip"
with ZipFile(oversize, "w", compression=ZIP_DEFLATED) as z:
    z.writestr("album.tar", album)
header = bytearray(oversize.read_bytes())
for offset in (22, header.rindex(b"PK\x01\x02") + 24):
    struct.pack_into("<I", header, offset, (512 << 20) + 1)
oversize.write_bytes(header)
run("--archive-limit", oversize)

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
