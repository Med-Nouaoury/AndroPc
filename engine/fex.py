"""Puts FEX, which translates 64-bit programs, into build/added, from where added.py packs it.

  libarm64ecfex.dll        FEX 2612.1, from Hangover 12.0-rc3. It can keep translated code for the next start
  libarm64ecfex.so         its helper outside Windows, built from fex/helper.c
  libarmfex2608.dll        FEX 2608, from Hangover 11.16. The app returns to it when the other one fails on a phone
Run: python -I engine/fex.py        (wine.py calls this)
"""
import pathlib, struct, subprocess, sys, tarfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
import wine  # noqa: E402

NEW = ("hangover-12.0-rc3/hangover_12.0-rc3_dlls.tar", "794ba4d89d6555cda4fcdea80ecd04eb84e93f626cbb734d40fcfd169467b0a6",
       "https://github.com/AndreRH/hangover/releases/download/")
NAME = "libarm64ecfex"
OLDER = "libarmfex2608"  # as long as the other name, see rename()
WINDOWS = HERE / "build/added/lib/wine/aarch64-windows"
UNIX = HERE / "build/added/lib/wine/aarch64-unix"


def rename(library, name):
    """Wine finds its own libraries by the name that is written in their list of exports, whatever the file is called."""
    data = bytearray(library)
    pe = struct.unpack_from("<I", data, 60)[0]
    sections = [struct.unpack_from("<8sIIII", data, pe + 24 + struct.unpack_from("<H", data, pe + 20)[0] + 40 * i) for i in range(struct.unpack_from("<H", data, pe + 6)[0])]
    at = lambda rva: next(rva - start + offset for _, size, start, stored, offset in sections if start <= rva < start + max(size, stored))
    exports = struct.unpack_from("<I", data, pe + 24 + 112)[0]
    where = at(struct.unpack_from("<I", data, at(exports) + 12)[0])
    old = bytes(data[where:data.index(0, where)])
    assert old == f"{NAME}.dll".encode() and len(old) == len(name), (old, name)
    data[where:where + len(name)] = name.encode()
    return bytes(data)


def main():
    WINDOWS.mkdir(parents=True, exist_ok=True)
    UNIX.mkdir(parents=True, exist_ok=True)
    with tarfile.open(wine.fetch(NEW)) as tar:
        (WINDOWS / f"{NAME}.dll").write_bytes(tar.extractfile(f"{NAME}.dll").read())
    older = next(p for p in wine.PACKAGES if NAME in p[0])
    for tar, member in wine.members(wine.fetch(older)):
        if member.name.endswith(f"/{NAME}.dll") and member.isfile():
            (WINDOWS / f"{OLDER}.dll").write_bytes(rename(tar.extractfile(member).read(), f"{OLDER}.dll"))
    files = [WINDOWS / f"{NAME}.dll", WINDOWS / f"{OLDER}.dll"]
    for file in files:
        subprocess.run([wine.tool("llvm-strip*"), "--strip-debug", str(file)], check=True)
        assert file.read_bytes()[64:80] == b"Wine builtin DLL", file
    wine.build([str(HERE / "fex/helper.c"), "-shared", "-fPIC", "-fvisibility=hidden", f"-Wl,-soname,{NAME}.so"], UNIX / f"{NAME}.so")
    print(*(f"{f.name} {f.stat().st_size}" for f in (*files, UNIX / f"{NAME}.so")), sep="\n")


if __name__ == "__main__":
    main()
