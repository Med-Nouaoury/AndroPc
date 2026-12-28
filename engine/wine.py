"""Prepares the Windows layer (Wine for 32-bit and 64-bit programs) for Playcrest.

Downloads pinned Termux packages, checks them, keeps what games need, removes debug
data, and packs the result into the app:
  app/src/main/assets/wine/*.tar.xz   Wine and the graphics driver for Adreno chips (Mesa's Turnip),
                                      unpacked by the app on first use
  app/src/main/assets/layers          DXVK and VKD3D-Proton, which turn DirectX into Vulkan
  app/src/main/jniLibs/arm64-v8a      the programs Android must be able to start
Run: python -I engine/wine.py        (or "python -I engine/wine.py layers" for the DirectX layers alone)
Needs Python 3.14 or later, which can read .zst files.
"""
import compression.zstd, concurrent.futures as cf, glob, hashlib, io, lzma, os, pathlib, re, shutil, subprocess, sys, tarfile, threading, urllib.request

HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE / "build"
DEBS = BUILD / "debs"
OUT = BUILD / "wine"
HEADERS = BUILD / "wine-headers"
MAIN_DIR = HERE.parent / "app" / "src" / "main"
ASSETS = MAIN_DIR / "assets" / "wine"
PROGRAMS = MAIN_DIR / "jniLibs" / "arm64-v8a"
PARTS = 6
MAIN = "https://packages.termux.dev/apt/termux-main/"
X11 = "https://packages.termux.dev/apt/termux-x11/"
USR = "./data/data/com.termux/files/usr/"
WINE = USR + "opt/hangover-wine/"
STRIP_TYPES = (".dll", ".exe", ".sys", ".drv", ".ocx", ".cpl", ".acm", ".ax", ".com", ".so")
SKIP_TYPES = (".a", ".dll16", ".exe16", ".drv16", ".mod16", ".vxd")
SKIP_NAMES = {"icudtl.dat", "wine-preloader"}  # ICU data is 30 MB and games do not use it

# path in the repository, sha256
PACKAGES = [l.split() + [base] for base, block in ((X11, """
pool/main/h/hangover-wine/hangover-wine_11.16_aarch64.deb 2ec9527cb71d75b9ba7cd70024e170d059ffe1c599b8760d668733b7842a8c92
pool/main/h/hangover-libarm64ecfex/hangover-libarm64ecfex_11.16_aarch64.deb 510169665965c6133e7095b74d5ba0e6c825f4962c838b75a719d4bfb3e00159
"""), (MAIN, """
pool/main/f/fontconfig/fontconfig_2.18.4_aarch64.deb c0e36ace6e698259bb362925f377e0c3d728079ee124d7c3655de6900da43b10
pool/main/libe/libexpat/libexpat_2.11.0_aarch64.deb ac744cb7cd047997da4410ca11d356ca9c952aa474b14a0032414d5677e0fbf1
pool/main/f/freetype/freetype_2.15.0_aarch64.deb fe217807b22aa40029874eb1d9e01b89a01b5f1e4f0556c4de9c8e83c4db4256
pool/main/libb/libbz2/libbz2_1.0.8-8_aarch64.deb 4335d7f060650b0aabef545d1334c2f9f280223d5962e13c24a00ec934b794ba
pool/main/libp/libpng/libpng_1.6.59_aarch64.deb 32d61f0b1a60cf7283aa3a80e288737493df2c6b84c8c749606b77c94a10f2b2
pool/main/z/zlib/zlib_1.4_aarch64.deb e3027565ae50bcd8ba5113c988b589754ae192c9cc3e6afbe3e4ed7c06b2598e
pool/main/b/brotli/brotli_1.2.1_aarch64.deb 4fba29438b2b44f8470d52173b4548e938542dc2fc632f8699be5a284cbb9485
pool/main/m/mesa-vulkan-icd-freedreno/mesa-vulkan-icd-freedreno_26.3.3_aarch64.deb 81466dd9ca170a3715953d50015f15b9f98a5b8199bccb9db46cbb0374e0005d
pool/main/libc/libc++/libc++_30_aarch64.deb 53d0b84a7ba7459024257cb94d5b136fe13ef858567f65a8064b35950799f2ca
pool/main/liba/libandroid-shmem/libandroid-shmem_0.7_aarch64.deb 0da3a24d558b93c92bcf8d611e0826a99ff96e396b148e6cdf33b47c47c57ff6
pool/main/libd/libdrm/libdrm_2.4.134_aarch64.deb 0cbe82140cf325c15473fbf53a3711fc7a2fb88e36a3eea58a3267c461ab4a17
pool/main/libx/libx11/libx11_1.8.14_aarch64.deb c5206ee9cc26a63985d110b57bc24f23c7c97505e6100c4d6a8547a1aeed5532
pool/main/libx/libxcb/libxcb_1.17.0-1_aarch64.deb 191c3642b6a8c754bc75b69b94a81858ecb5f18766dc085aff55559b8087ad34
pool/main/libx/libxshmfence/libxshmfence_1.3.3-1_aarch64.deb 7644c2969c2ce4d763785bd2a85eb32ccf8e5ad40228cd92b193f7edb6398d92
pool/main/libw/libwayland/libwayland_1.26.0_aarch64.deb f03ea02f7d523399514e2463c5459dab234b802bbda41a61c0340b4011dc773d
pool/main/z/zstd/zstd_1.6.0_aarch64.deb c487af7d68664585cc5187330acc7a7a054614cb742fcbb1d8a62e214bb3368a
pool/main/liba/libandroid-support/libandroid-support_29-1_aarch64.deb f2f145d6135ad4843ac9670153be3e3944dc1e6f1736d46d2306c28f2b86f517
pool/main/libx/libxau/libxau_1.0.12-2_aarch64.deb 2d86bed61ce89dd8fdb55e565aede10155f2ce3adaccb61d5f1375aec3314083
pool/main/libx/libxdmcp/libxdmcp_1.1.5-2_aarch64.deb caea0cf5c0028af0840774094b8900ef7afffd8f9bbd7b1abfbe66851f0d6077
pool/main/libf/libffi/libffi_3.8.3_aarch64.deb b02d4d1ce52c70c621f2c550d4b79b465b5ab4b89a0f29719657ccef946de73b
""")) for l in block.split("\n") if l.strip()]

DXVK = ("dxvk-3.2.1.tar.gz", "18798917339c189a6b310f7f72a52fb85bbffc3b2c947b7934b5d271e522405c",
        "https://github.com/doitsujin/dxvk/releases/download/v3.2.1/")
VKD3D = ("vkd3d-proton-3.2.tar.zst", "48c7bec7ce0846d045d97998a66a9d1a34bc7643ef6dae75a3cb81e810d08d9b",
         "https://github.com/HansKristian-Work/vkd3d-proton/releases/download/v3.2/")

# What games ask for by name. DirectX 12 games are all 64-bit. Wine's own dxgi needs OpenGL.
DXVK_FILES = ("d3d8.dll", "d3d9.dll", "d3d10core.dll", "d3d11.dll", "dxgi.dll")
VKD3D_FILES = ("d3d12.dll", "d3d12core.dll")

# Libraries that Wine and the app open by name; others are kept only when one of these needs them.
OPENED = ("libfreetype.so", "libfontconfig.so", "libvulkan_freedreno.so")


def tool(name):
    sdk = os.environ.get("ANDROID_HOME") or os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
    return sorted(glob.glob(sdk + "/ndk/*/toolchains/llvm/prebuilt/*/bin/" + name))[-1]


def fetch(package):
    path, digest, base = package
    target = DEBS / path.rsplit("/", 1)[-1]
    if not target.exists():
        target.write_bytes(urllib.request.urlopen(base + path, timeout=100).read())
    if hashlib.sha256(target.read_bytes()).hexdigest() != digest:
        target.unlink()
        sys.exit(f"wrong checksum: {path}")
    return target


class Part(io.RawIOBase):
    def __init__(self, file, size):
        self.file, self.left = file, size

    def readable(self):
        return True

    def read(self, count=-1):
        data = self.file.read(self.left if count < 0 else min(count, self.left))
        self.left -= len(data)
        return data


def members(deb):
    with open(deb, "rb") as file:
        assert file.read(8) == b"!<arch>\n"
        while header := file.read(60):
            size = int(header[48:58])
            if header.startswith(b"data.tar.xz"):
                with tarfile.open(fileobj=lzma.open(Part(file, size)), mode="r|") as tar:
                    for m in tar:
                        yield tar, m
                return
            file.seek(size + (size & 1), 1)


def place(name):
    """Where a packaged file goes in the finished folder, or None to leave it out."""
    base = name.rsplit("/", 1)[-1]
    if base.endswith(SKIP_TYPES) or base in SKIP_NAMES:
        return None
    if name.startswith(WINE):
        rel = name[len(WINE):]
        if rel.startswith("lib/wine/") or rel.startswith("share/wine/") or rel == "bin/wineserver":
            return rel
    elif name.startswith(USR + "lib/") and name.count("/") == USR.count("/") + 1 and ".so" in base:
        return "lib/" + base
    return None


# Termux builds its own folder into Wine for the server socket; ours must not be longer.
PATHS = (
    (b"/data/data/com.termux/files/usr/tmp/.wine-%u", b"/data/data/com.andropc.app/cache/.wine-%u"),
    (b"/data/data/com.termux/files/usr/opt/hangover-wine", b"/data/data/com.andropc.app/files/wine"),
)


# Where a library looks for others: its own folder, or lib/ seen from lib/wine/aarch64-unix.
OLD_LIBRARIES = b"\0/data/data/com.termux/files/usr/lib\0"
LIBRARIES = b"\0$ORIGIN:$ORIGIN/../..".ljust(len(OLD_LIBRARIES), b"\0")


def repath(data):
    for old, new in PATHS:
        start = data.find(old)
        assert start >= 0, old
        while start >= 0:
            end = data.index(b"\0", start)
            data = data[:start] + data[start:end].replace(old, new).ljust(end - start, b"\0") + data[end:]
            start = data.find(old)
    return data


# Wine crashes when fontconfig is missing. It only needs to know Wine's own fonts.
FONTS = """<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <dir>/data/data/com.andropc.app/files/wine/share/wine/fonts</dir>
  <cachedir>/data/data/com.andropc.app/cache/fontconfig</cachedir>
</fontconfig>
"""


def build(arguments, target):
    clang = tool("clang.exe") if os.name == "nt" else tool("clang")
    subprocess.run([clang, "--target=aarch64-linux-android28", "-O2", "-Wall", "-Wextra", "-Werror", "-s",
                    "-Wl,-z,max-page-size=16384", *arguments, "-o", str(target)], check=True)


def pack():
    """Splits the folder into parts of similar size, so that both sides can work in parallel."""
    shutil.rmtree(ASSETS, ignore_errors=True)
    ASSETS.mkdir(parents=True)
    files = sorted((f for f in OUT.rglob("*") if f.is_file()), key=lambda f: (f.parent, f.suffix, f.name))
    share = sum(f.stat().st_size for f in files) / PARTS
    parts, done = [[] for _ in range(PARTS)], 0
    for f in files:
        parts[min(int(done / share), PARTS - 1)].append(f)
        done += f.stat().st_size

    def one(number):
        path = ASSETS / f"part{number}.tar.xz"
        with lzma.open(path, "wb", preset=6) as xz, tarfile.open(fileobj=xz, mode="w|", format=tarfile.USTAR_FORMAT) as tar:
            for f in parts[number]:
                info = tarfile.TarInfo(f.relative_to(OUT).as_posix())
                info.size = f.stat().st_size
                with open(f, "rb") as data:
                    tar.addfile(info, data)
        return hashlib.sha256(path.read_bytes()).hexdigest()

    with cf.ThreadPoolExecutor(PARTS) as pool:
        digests = list(pool.map(one, range(PARTS)))
    # The app unpacks again when this changes.
    version = hashlib.sha256("".join(digests).encode()).hexdigest()[:16]
    (ASSETS / "version").write_text(f"{version} {len(files)} {PARTS}")


def check_setup():
    """Wine's first run copies the files that wine.inf lists, and tries forever when one is missing."""
    text = (OUT / "share/wine/wine.inf").read_text(encoding="utf-8")
    sections, lines = {}, []
    for line in text.splitlines():
        line = line.split(";")[0].strip()
        if line.startswith("["):
            lines = sections.setdefault(line[1:-1].lower(), [])
        elif line:
            lines.append(line)
    wanted = set()
    for names in re.findall(r"(?mi)^CopyFiles=(.*)$", text):
        for name in names.split(","):
            for line in sections[name.strip().lower()]:
                file, *source = [part.strip() for part in line.split(",")]
                # "@..." is a resource inside another file; a missing one is only skipped.
                if not (source and source[0].startswith('"@')):
                    wanted.add((source[0] if source and source[0] else file).lower())
    assert len(wanted) > 50, "wine.inf was not understood"
    missing = wanted - {f.name.lower() for f in OUT.rglob("*")}
    if missing:
        sys.exit(f"wine.inf needs files that are left out: {sorted(missing)}")


def keep_needed_libraries():
    """Drops libraries nothing uses, and checks that the others find every function they need."""
    nm, readelf = tool("llvm-nm*"), tool("llvm-readelf*")
    system = pathlib.Path(nm).parents[1] / "sysroot/usr/lib/aarch64-linux-android"

    def lines(program, *arguments):
        return subprocess.run([program, *arguments], capture_output=True, text=True, check=True).stdout.splitlines()

    def functions(file, kind):
        return {line.split()[-1].split("@")[0] for line in lines(nm, "-D", kind, str(file)) if " w " not in line and " v " not in line}

    todo = [*(OUT / "lib/wine/aarch64-unix").glob("*.so"), *(OUT / "lib" / name for name in OPENED)]
    known, used, offered, wanted = {f.name for f in todo}, set(OPENED), set(), {}
    while todo:
        file = todo.pop()
        offered |= functions(file, "--defined-only")
        wanted[file.name] = functions(file, "--undefined-only")
        for line in lines(readelf, "-d", str(file)):
            if "(NEEDED)" not in line:
                continue
            name = line.split("[")[1].rstrip("]")
            if name in known:
                continue
            known.add(name)
            if (OUT / "lib" / name).exists():
                used.add(name)
                todo.append(OUT / "lib" / name)
            elif (system / "30" / name).exists():
                offered |= functions(system / "30" / name, "--defined-only")
            else:
                print(f"{file.name} will not load: it needs {name}")
    for name in ("libvulkan_freedreno.so", *used):
        lost = wanted[name] - offered
        if lost:
            sys.exit(f"{name} needs functions that nothing has: {sorted(lost)[:8]}")
    for file in (OUT / "lib").iterdir():
        if file.is_file() and file.name not in used:
            file.unlink()


def unpack_layers(dxvk, vkd3d):
    """The app puts x64 into Windows' system32 and x86 into syswow64. native.py then replaces those in x64."""
    folder = ASSETS.parent / "layers"
    shutil.rmtree(folder, ignore_errors=True)
    for bits in ("x86", "x64"):
        (folder / bits).mkdir(parents=True)
    with tarfile.open(dxvk) as tar:
        for name in DXVK_FILES:
            for source, bits in (("x32", "x86"), ("x64", "x64")):
                (folder / bits / name).write_bytes(tar.extractfile(f"dxvk-3.2.1/{source}/{name}").read())
    with compression.zstd.open(vkd3d) as data, tarfile.open(fileobj=io.BytesIO(data.read())) as tar:
        for name in VKD3D_FILES:
            (folder / "x64" / name).write_bytes(tar.extractfile(f"vkd3d-proton-3.2/x64/{name}").read())


def winestart():
    build([str(HERE / "winestart.c"), "-fPIE", "-pie", "-rdynamic", "-ldl"], PROGRAMS / "libwinestart.so")


def main():
    DEBS.mkdir(parents=True, exist_ok=True)
    shutil.rmtree(OUT, ignore_errors=True)
    strip = tool("llvm-strip*")
    with cf.ThreadPoolExecutor(6) as pool:
        layers = [pool.submit(fetch, layer) for layer in (DXVK, VKD3D)]
        debs = list(pool.map(fetch, PACKAGES))
    room = threading.Semaphore(32)

    def write(data, target):
        try:
            target.write_bytes(data)
            if target.name.endswith(STRIP_TYPES) or ".so." in target.name or b"\x7fELF" == data[:4]:
                r = subprocess.run([strip, "--strip-debug", str(target)], capture_output=True, text=True)
                if r.returncode:
                    return f"not stripped: {target.name}: {r.stderr.strip()[:150]}"
        finally:
            room.release()

    links, jobs = [], []
    with cf.ThreadPoolExecutor(6) as pool:
        for deb in debs:
            for tar, m in members(deb):
                if m.isfile() and m.name.startswith(WINE + "include/wine/") and not m.name.endswith(".idl"):
                    header = HEADERS / m.name[len(WINE + "include/wine/"):]
                    header.parent.mkdir(parents=True, exist_ok=True)
                    header.write_bytes(tar.extractfile(m).read())
                rel = place(m.name)
                if rel is None or m.isdir():
                    continue
                target = OUT / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                if m.issym() or m.islnk():
                    links.append((target, target.parent / m.linkname.rsplit("/", 1)[-1]))
                elif m.isfile():
                    data = tar.extractfile(m).read()
                    if target.name in ("wineserver", "ntdll.so"):
                        data = repath(data)
                    if data[:4] == b"\x7fELF":
                        data = data.replace(OLD_LIBRARIES, LIBRARIES)
                    room.acquire()
                    jobs.append(pool.submit(write, data, target))
        problems = [p for j in jobs if (p := j.result())]
    for _ in range(3):
        for target, source in links:
            if source.exists() and not target.exists():
                shutil.copyfile(source, target)
    PROGRAMS.mkdir(parents=True, exist_ok=True)
    (OUT / "bin/wineserver").unlink()
    subprocess.run([sys.executable, "-I", str(HERE / "quickwait.py")], check=True)
    (OUT / "lib/wine/aarch64-unix/wine").unlink()
    winestart()
    subprocess.run([sys.executable, "-I", str(HERE / "wowbox64.py"), str(HEADERS)], check=True)
    shutil.copyfile(BUILD / "wowbox64.dll", OUT / "lib/wine/aarch64-windows/wowbox64.dll")
    (OUT / "fonts.conf").write_text(FONTS, newline="\n")
    # Wine asks for this library by name, but Android has had its functions itself since version 9.
    empty = BUILD / "empty.c"
    empty.write_text("")
    build([str(empty), "-shared", "-Wl,-soname,libandroid-spawn.so"], OUT / "lib/libandroid-spawn.so")
    keep_needed_libraries()
    unpack_layers(*(layer.result() for layer in layers))
    print("\n".join(problems[:10]), f"{len(problems)} files not stripped")
    for d in sorted(p for p in OUT.rglob("*") if p.is_dir()):
        files = [f for f in d.iterdir() if f.is_file()]
        if files:
            print(f"{sum(f.stat().st_size for f in files) / 2**20:8.1f} MB {len(files):5} {d.relative_to(OUT).as_posix()}")
    check_setup()
    pack()
    shutil.rmtree(OUT)
    for script in ("native.py", "fex.py", "video.py", "secure.py", "opengl.py", "win32u.py", "winebus.py", "added.py", "dotnet.py"):
        subprocess.run([sys.executable, "-I", str(HERE / script)], check=True)
    print("packed:", sum(f.stat().st_size for f in ASSETS.iterdir()) >> 20, "MB", (ASSETS / "version").read_text())


if __name__ == "__main__":
    if sys.argv[1:] == ["layers"]:
        DEBS.mkdir(parents=True, exist_ok=True)
        unpack_layers(fetch(DXVK), fetch(VKD3D))
    elif sys.argv[1:] == ["start"]:
        winestart()
    else:
        main()
