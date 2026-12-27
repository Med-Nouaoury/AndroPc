"""Adds OpenGL: Mesa from Termux, whose driver "zink" turns OpenGL into Vulkan. Wine then shows its pictures through
win32u.so (win32u.py) and our libwindowsvulkan.so.

  libEGL.so.1      ours, what Wine opens (opengl/egl.c)
  libEGL_mesa.so, libgallium-*.so   Mesa, without the desktop and the compiler that only its other drivers need

They go to build/added, which added.py packs into the app.
Run: python -I engine/opengl.py       (wine.py calls it)
"""
import pathlib, sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
import secure, video, wine

WORK = HERE / "build/opengl"
MESA = ("pool/main/m/mesa/mesa_26.3.3_aarch64.deb",
        "8430d58f28ed54e26e61ae69aa12031a0f9d9b3d3d61894e0a44fd3959ba0663", wine.MAIN)
PARTS = ("libEGL_mesa.so", "libgallium-26.3.3.so")
# The packaged Wine and the Vulkan driver have these.
PRESENT = {"libdrm.so", "libz.so.1", "libzstd.so.1", "libc++_shared.so"}
# Stands for every library that is left out. Not longer than any of their names.
UNUSED = "libnox.so"


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    folder = video.ADDED / "lib"
    folder.mkdir(parents=True, exist_ok=True)
    for tar, m in wine.members(wine.fetch(MESA)):
        name = m.name.rpartition("/")[2]
        if m.isfile() and m.name.startswith(wine.USR + "lib/") and name in PARTS:
            (WORK / name).write_bytes(tar.extractfile(m).read())
    system = pathlib.Path(video.tool("llvm-nm")).parents[1] / "sysroot/usr/lib/aarch64-linux-android/30"
    # The other packages are the ones that wine.py puts into the app.
    present = {}
    for package in wine.PACKAGES:
        if not any(part in package[0] for part in ("/libdrm/", "/zlib/", "/zstd/", "/libc++/")):
            continue
        for tar, m in wine.members(wine.fetch(package)):
            name = m.name.rpartition("/")[2]
            if m.isfile() and m.name.startswith(wine.USR + "lib/") and ".so" in name:
                present[name] = tar.extractfile(m).read()
    offered = set()
    for name, data in present.items():
        (WORK / name).write_bytes(data)
        offered |= video.functions(WORK / name, "--defined-only")
    for file in (*(system / name for name in video.SYSTEM), *(WORK / name for name in PARTS)):
        offered |= video.functions(file, "--defined-only")
    wanted = set().union(*(video.functions(WORK / name, "--undefined-only") for name in PARTS))
    lost = sorted(wanted - offered - {"__emutls_get_address"})
    # Neither the desktop's windows nor compiling for the processor is ever asked for.
    odd = [name for name in lost if not name.startswith(
        ("LLVM", "_ZN4llvm", "_ZNK4llvm", "_ZTIN4llvm", "_ZTVN4llvm", "_ZThn16_N4llvm", "xcb_", "X", "wl_", "gbm_", "xshmfence_", "libandroid_shm"))]
    assert not odd, odd
    (WORK / "none.c").write_text("".join(f"long {name}(void) {{ return 0; }}\n" for name in lost) + secure.PER_THREAD)
    wine.build([WORK / "none.c", "-shared", "-fPIC", "-fno-builtin", f"-Wl,-soname,{UNUSED}"], folder / UNUSED)
    for name in PARTS:
        file = folder / name
        file.write_bytes(video.trim((WORK / name).read_bytes(), {*PARTS, *PRESENT, *video.SYSTEM}, UNUSED))
        video.run(video.tool("llvm-strip"), "--strip-debug", file)
        print(f"{file.stat().st_size >> 10:7} KB {name}")
    wine.build([HERE / "opengl/egl.c", "-shared", "-fPIC", "-fvisibility=hidden", "-Wl,-soname,libEGL.so.1", "-ldl",
                "-Wl,--enable-new-dtags,-rpath,$ORIGIN"], folder / "libEGL.so.1")
    print(f"{len(lost)} functions stand for libraries that are left out")


if __name__ == "__main__":
    main()
