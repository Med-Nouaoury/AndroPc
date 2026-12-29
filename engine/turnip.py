"""Builds Mesa's Turnip, the driver for Adreno chips, for the app:

    python engine/turnip.py            configures once, then builds what changed

The source and flex/bison come from their official pages, by hand and once:
  engine/build/mesa/src/mesa-26.3.3        https://archive.mesa3d.org/mesa-26.3.3.tar.xz
  engine/build/mesa/tools/flexbison        https://github.com/lexxmark/winflexbison (2.5.26)

It talks to the phone's own kernel driver (KGSL) and has no windows of its own: our Vulkan
library (windows_vulkan.cpp) shows the pictures. So it needs none of X11, Wayland and DRM.
"""
import os, pathlib, subprocess, sys

HERE = pathlib.Path(__file__).resolve().parent
BUILD = HERE / "build/mesa"
SOURCE = BUILD / "src/mesa-26.3.3"
SDK = pathlib.Path(os.environ.get("ANDROID_HOME") or pathlib.Path.home() / "AppData/Local/Android/Sdk")
NDK = sorted((SDK / "ndk").iterdir())[-1] / "toolchains/llvm/prebuilt/windows-x86_64"
MESON = HERE / "build/native/meson/meson.py"
OPTIONS = """
    platforms= vulkan-drivers=freedreno gallium-drivers= freedreno-kmds=kgsl
    egl=disabled gbm=disabled glx=disabled opengl=false gles1=disabled gles2=disabled glvnd=disabled
    llvm=disabled zstd=disabled expat=disabled xmlconfig=disabled libunwind=disabled valgrind=disabled
    display-info=disabled spirv-tools=disabled perfetto=false build-tests=false vulkan-layers= tools=
    b_ndebug=true cpp_rtti=false default_library=static
""".split()


# Small changes to the source, each made once: file, what is there, what comes in its place.
CHANGES = [
    # A check of the style of its own source, which does not know Windows' paths.
    ("src/freedreno/meson.build", "elif check_xml_includes.returncode() != 0", "elif false"),
    # flex runs on Windows here, but its output is for Android.
    ("meson.build", "prog_flex = [prog_flex, '--wincompat']", "prog_flex = [prog_flex]"),
    # Memory that comes from an Android window. No Windows program has any, and apps do not get this function.
    ("src/freedreno/vulkan/tu_device.cc", "#if DETECT_OS_ANDROID\n      const native_handle_t *handle",
     "#if 0\n      const native_handle_t *handle"),
    # Android keeps sync_wait from apps. Mesa has its own, for kernels since 4.7, and Android 11 needs a newer one.
    ("src/util/libsync.h", "#if DETECT_OS_ANDROID\n/* On Android, rely", "#if 0\n/* On Android, rely"),
]


def change():
    for name, old, new in CHANGES:
        file = SOURCE / name
        text = file.read_text(encoding="utf-8")
        if new in text:
            continue
        if text.count(old) != 1:
            sys.exit(f"{name} is not the file these changes are for")
        file.write_text(text.replace(old, new), encoding="utf-8", newline="\n")


def tool(pattern, folder=SDK):
    found = sorted(folder.glob(pattern))
    if not found:
        sys.exit(f"{pattern} is missing in {folder}")
    return found[-1].as_posix()


def cross_file():
    bin_ = (NDK / "bin").as_posix()
    # Mesa has stand-ins for those of Android's own headers that apps do not get.
    stub = (SOURCE / "include/android_stub").as_posix()
    flags = f"['--target=aarch64-linux-android30', '-fPIC', '-O2', '-Wno-error', '-isystem', '{stub}']"
    link = "['--target=aarch64-linux-android30', '-static-libstdc++', '-Wl,-z,max-page-size=16384', '-Wl,--gc-sections', '-llog']"
    file = BUILD / "android.ini"
    file.write_text(f"""[binaries]
c = '{bin_}/clang.exe'
cpp = '{bin_}/clang++.exe'
ar = '{bin_}/llvm-ar.exe'
strip = '{bin_}/llvm-strip.exe'
nm = '{bin_}/llvm-nm.exe'
flex = '{tool("win_flex.exe", BUILD / "tools/flexbison")}'
bison = '{tool("win_bison.exe", BUILD / "tools/flexbison")}'
glslangValidator = '{tool("emulator/**/glslangValidator.exe")}'
pkg-config = 'none'
[built-in options]
c_args = {flags}
cpp_args = {flags}
c_link_args = {link}
cpp_link_args = {link}
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8-a'
endian = 'little'
""")
    return file


def main():
    change()
    out = BUILD / "out"
    ninja = tool("cmake/*/bin/ninja.exe")
    extra = [pathlib.Path(tool("emulator/**/glslangValidator.exe")).parent, BUILD / "tools/flexbison", NDK / "bin"]
    environment = {**os.environ, "NINJA": ninja, "PATH": os.pathsep.join(map(str, extra)) + os.pathsep + os.environ["PATH"]}
    with open(BUILD / "build.log", "w") as log:
        if not (out / "build.ninja").exists():
            done = subprocess.run([sys.executable, "-I", str(MESON), "setup", "--cross-file", str(cross_file()), "--buildtype", "release",
                                   "--wrap-mode", "nodownload",  # meson would fetch other projects by itself
                                   *(f"-D{x}" for x in OPTIONS), str(out), str(SOURCE)], env=environment, stdout=log, stderr=log)
            if done.returncode:
                sys.exit("not configured, see engine/build/mesa/build.log")
        jobs = str(max(2, (os.cpu_count() or 4) - 4))
        done = subprocess.run([ninja, "-C", str(out), "-j", jobs, "-k", "0", *sys.argv[1:]], env=environment, stdout=log, stderr=log)
    sys.exit("not built, see engine/build/mesa/build.log" if done.returncode else 0)


if __name__ == "__main__":
    main()
