"""Puts FEX, which translates 64-bit programs, into build/added, from where added.py packs it.

  libarm64ecfex.dll        FEX 2612.1, from Hangover 12.0-rc3. It can keep translated code for the next start
  libarm64ecfex.so         its helper outside Windows, built from fex/helper.c
  libarm64ecfex-2608.dll   FEX 2608, from Hangover 11.16. The app returns to it when the other one fails on a phone
Run: python -I engine/fex.py        (wine.py calls this)
"""
import pathlib, subprocess, sys, tarfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
import wine  # noqa: E402

NEW = ("hangover-12.0-rc3/hangover_12.0-rc3_dlls.tar", "794ba4d89d6555cda4fcdea80ecd04eb84e93f626cbb734d40fcfd169467b0a6",
       "https://github.com/AndreRH/hangover/releases/download/")
NAME = "libarm64ecfex"
WINDOWS = HERE / "build/added/lib/wine/aarch64-windows"
UNIX = HERE / "build/added/lib/wine/aarch64-unix"


def main():
    WINDOWS.mkdir(parents=True, exist_ok=True)
    UNIX.mkdir(parents=True, exist_ok=True)
    with tarfile.open(wine.fetch(NEW)) as tar:
        (WINDOWS / f"{NAME}.dll").write_bytes(tar.extractfile(f"{NAME}.dll").read())
    older = next(p for p in wine.PACKAGES if NAME in p[0])
    for tar, member in wine.members(wine.fetch(older)):
        if member.name.endswith(f"/{NAME}.dll") and member.isfile():
            (WINDOWS / f"{NAME}-2608.dll").write_bytes(tar.extractfile(member).read())
    for file in WINDOWS.glob(f"{NAME}*.dll"):
        subprocess.run([wine.tool("llvm-strip*"), "--strip-debug", str(file)], check=True)
        assert file.read_bytes()[64:80] == b"Wine builtin DLL", file
    wine.build([str(HERE / "fex/helper.c"), "-shared", "-fPIC", "-fvisibility=hidden", f"-Wl,-soname,{NAME}.so"], UNIX / f"{NAME}.so")
    print(*(f"{f.name} {f.stat().st_size}" for f in (*WINDOWS.glob(f"{NAME}*"), UNIX / f"{NAME}.so")), sep="\n")


if __name__ == "__main__":
    main()
