"""Packs what the other scripts put into build/added, which the app unpacks over the packaged Wine:

  app/src/main/assets/wine/added.tar.xz, and added.txt with its version
Run: python -I engine/added.py       (after fex.py, video.py, secure.py, opengl.py, win32u.py and winebus.py; wine.py calls them all)
"""
import hashlib, lzma, pathlib, tarfile

HERE = pathlib.Path(__file__).resolve().parent
ADDED = HERE / "build/added"
ASSETS = HERE.parent / "app/src/main/assets/wine"


def main():
    path = ASSETS / "added.tar.xz"
    files = sorted((f for f in ADDED.rglob("*") if f.is_file()), key=lambda f: (f.parent, f.suffix, f.name))
    with lzma.open(path, "wb", preset=6) as xz, tarfile.open(fileobj=xz, mode="w|", format=tarfile.USTAR_FORMAT) as tar:
        for f in files:
            info = tarfile.TarInfo(f.relative_to(ADDED).as_posix())
            info.size = f.stat().st_size
            with open(f, "rb") as data:
                tar.addfile(info, data)
    version = hashlib.sha256(path.read_bytes()).hexdigest()[:16]
    (ASSETS / "added.txt").write_text(version)
    print(f"packed: {len(files)} files, {path.stat().st_size / 2**20:.1f} MB, {version}")


if __name__ == "__main__":
    main()
