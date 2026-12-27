"""Packs Wine Mono, which runs .NET Framework programs and games made with XNA, for the app:

  app/src/main/assets/wine/dotnet.tar.xz, and dotnet.txt with its version. The app unpacks it into Wine's share/mono.

Its links are too long for plain tar files, so they are listed in share/mono/links, which the app reads.
Run: python -I engine/dotnet.py       (wine.py calls it; takes about a minute)
"""
import hashlib, io, lzma, pathlib, posixpath, tarfile, urllib.request

HERE = pathlib.Path(__file__).resolve().parent
ASSETS = HERE.parent / "app/src/main/assets/wine"
VERSION = "11.3.0"  # the one that this Wine asks for: WINE_MONO_VERSION in dlls/mscoree/mscoree_private.h
SOURCE = HERE / f"build/debs/wine-mono-{VERSION}-x86.tar.xz"
URL = f"https://dl.winehq.org/wine/wine-mono/{VERSION}/{SOURCE.name}"
SHA256 = "54a1b0111c3fe4b785eae688af94d27e64995707ad648b6fee8000381b80d298"


def unneeded(name):
    """What only serves to build programs: descriptions of older versions, compilers and their tools."""
    part = name.split("/")
    if part[:2] != ["lib", "mono"] or len(part) < 4:
        return False
    return part[2].endswith("-api") or part[2] in ("4.0", "xbuild", "xbuild-frameworks", "msbuild", "lldb") \
        or part[-1].startswith("Microsoft.CodeAnalysis")


def main():
    if not SOURCE.exists():
        SOURCE.parent.mkdir(parents=True, exist_ok=True)
        urllib.request.urlretrieve(URL, SOURCE)
    if hashlib.sha256(SOURCE.read_bytes()).hexdigest() != SHA256:
        raise SystemExit(f"{SOURCE.name} is not the expected file")
    path = ASSETS / "dotnet.tar.xz"
    names, links = set(), {}
    with tarfile.open(SOURCE, "r|xz") as old, lzma.open(path, "wb", preset=6) as xz, \
            tarfile.open(fileobj=xz, mode="w|", format=tarfile.USTAR_FORMAT) as new:
        def add(name, size, data):
            info = tarfile.TarInfo("share/mono/" + name)
            info.size = size
            new.addfile(info, data)

        for m in old:
            name = m.name.partition("/")[2]
            if m.isdir() or unneeded(name):
                continue
            if m.issym():
                links[name] = posixpath.normpath(posixpath.join(posixpath.dirname(name), m.linkname))
            elif m.isfile():
                add(name, m.size, old.extractfile(m))
                names.add(name)
            else:
                raise SystemExit(f"unexpected kind of file: {m.name}")
        lost = [name for name, target in links.items() if target not in names]
        if lost:
            raise SystemExit(f"these point to something that is not packed: {lost}")
        text = "".join(f"{name}\t{target}\n" for name, target in links.items()).encode()
        add("links", len(text), io.BytesIO(text))
    version = hashlib.sha256(path.read_bytes()).hexdigest()[:16]
    (ASSETS / "dotnet.txt").write_text(version)
    print(f"packed: {len(names)} files and {len(links)} links, {path.stat().st_size / 2**20:.1f} MB, {version}")


if __name__ == "__main__":
    main()
