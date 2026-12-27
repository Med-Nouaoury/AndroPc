"""Builds video and sound playback for games, which the packaged Wine leaves out.

  winegstreamer.dll   Wine's own Windows side, from the source of the packaged Wine, for 32 and 64 bits
  winegstreamer.so    our Android side of it, which reads and decodes with FFmpeg (video/video.c)
  winedmo.so          Wine's reader of video files, which the package has without FFmpeg
  libav*.so           FFmpeg from Termux, without the many libraries that it only needs for rare formats
  addlibrary*.exe     writes the first one into the Windows registry (video/addlibrary.c)

They go to build/added, which added.py packs into the app, and to the app's layers.
Run: python -I engine/video.py       (after wine.py, which unpacks the headers; wine.py also calls this)
Needs the Android NDK, and Visual Studio's libraries for Windows.
"""
import concurrent.futures as cf, os, pathlib, re, shutil, struct, subprocess, sys, tarfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
import quickwait, wine, winesource

WORK = HERE / "build/video"
SOURCE = WORK / "source"
FFMPEG = WORK / "ffmpeg"
ADDED = HERE / "build/added"
APP = HERE.parent / "app/src/main/assets"
FFMPEG_DEB = ("pool/main/f/ffmpeg/ffmpeg_9.1-6_aarch64.deb",
              "24b60902e5caf53b7944934f5156c838a8ce2bbacea89407d85f7d84d3b0458f", wine.MAIN)
PARTS = ("libavutil.so.61", "libswresample.so.7", "libswscale.so.10", "libavcodec.so.63", "libavformat.so.63")
SYSTEM = {"libc.so", "libm.so", "libdl.so"}
# Stands for every library that is left out. Not longer than any of their names.
UNUSED = "libnone.so"

NEEDED = re.compile(r"dlls/(winegstreamer|winedmo|msvproc|colorcnv)/\w+\.[ch]$|libs/strmbase/\w+\.c$|libs/winecrt0/(unix_lib|debug)\.c$|include/wine/[^/]+\.h$")
WINDOWS_SIDE = ["dlls/winegstreamer/" + name for name in
                ("aac_decoder main media_sink media_source mfplat quartz_parser quartz_transform video_decoder "
                 "video_encoder wg_sample wm_reader wma_decoder").split()]
WINDOWS_SIDE += ["libs/strmbase/" + name for name in "dispatch filter mediatype pin pospass renderer seeking".split()]
WINDOWS_SIDE += ["libs/winecrt0/unix_lib", "libs/winecrt0/debug", "dlls/msvproc/video_processor", "dlls/colorcnv/color_converter"]
# The unpacked files belong to this script. Another number here makes it unpack them again.
UNPACKED = "2"
# How the converters of msvproc and colorcnv reach FFmpeg, see video/pictures/pictures.h.
CONVERT = """
struct wg_picture
{
    UINT64 planes[4];
    INT32 strides[4];
    UINT32 format, width, height;
};

struct wg_convert_params
{
    UINT64 scaler;
    UINT32 rows;
    struct wg_picture side[2]; /* what comes in and what goes out */
};

enum unix_funcs
"""
CONVERTERS = """
    extern IClassFactory video_processor_factory, color_converter_factory;

    if (IsEqualGUID(clsid, &CLSID_VideoProcessorMFT))
        return IClassFactory_QueryInterface(&video_processor_factory, iid, out);
    if (IsEqualGUID(clsid, &CLSID_CColorConvertDMO))
        return IClassFactory_QueryInterface(&color_converter_factory, iid, out);

    if (!init_gstreamer())
        return CLASS_E_CLASSNOTAVAILABLE;

    if (SUCCEEDED(hr = mfplat_get_class_object("""
LIBRARIES = ("ole32 oleaut32 msdmo user32 advapi32 mfplat mf strmiids mfuuid wmcodecdspuuid dmoguids uuid ntdll kernel32 "
             "libcmt libucrt libvcruntime delayimp legacy_stdio_definitions").split()
EXPORTS = """LIBRARY winegstreamer.dll
EXPORTS
DllCanUnloadNow PRIVATE
DllGetClassObject PRIVATE
DllRegisterServer PRIVATE
DllUnregisterServer PRIVATE
winegstreamer_create_wm_sync_reader
winegstreamer_create_video_decoder
"""


def tool(name):
    return wine.tool(name + (".exe" if os.name == "nt" else ""))


def run(*command):
    done = subprocess.run(list(map(str, command)), capture_output=True, text=True)
    if done.returncode:
        sys.exit((done.stdout + done.stderr)[:4000])
    return done.stdout


def change(name, *changes):
    file = SOURCE / name
    text = file.read_text(encoding="utf-8")
    for old, new in changes:
        assert text.count(old) == 1, (name, old, text.count(old))
        text = text.replace(old, new)
    file.write_text(text, encoding="utf-8", newline="\n")


def unpack():
    done = SOURCE / "done"
    if not done.exists() or done.read_text() != UNPACKED:
        shutil.rmtree(SOURCE, ignore_errors=True)
        with tarfile.open(winesource.archive()) as tar:
            for m in tar:
                name = m.name.partition("/")[2]
                if m.isfile() and NEEDED.match(name):
                    target = SOURCE / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(tar.extractfile(m).read())
        for header in wine.HEADERS.glob("*.h"):  # among them those that Wine generates
            shutil.copyfile(header, SOURCE / "include/wine" / header.name)
        # FFmpeg also writes from threads of its own, where Wine's log would crash.
        change("dlls/winedmo/unixlib.c", ("av_log_set_callback( vlog );", "av_log_set_level( AV_LOG_FATAL );"))
        change("dlls/winegstreamer/unixlib.h", ("\nenum unix_funcs\n", CONVERT), (
            "    unix_wg_muxer_finalize,\n", "    unix_wg_muxer_finalize,\n\n    unix_wg_convert,\n"))
        change("dlls/winegstreamer/main.c", (
            "\n    if (!init_gstreamer())\n        return CLASS_E_CLASSNOTAVAILABLE;\n\n    if (SUCCEEDED(hr = mfplat_get_class_object(", CONVERTERS))
        # Wine leaves out that this kind has its two color planes the other way around.
        for name, kind in (("msvproc/video_processor", "MFVideoFormat"), ("colorcnv/color_converter", "MEDIASUBTYPE")):
            old = f"/* {kind}_YV12 */   case MAKEFOURCC('Y','V','1','2'): return AV_PIX_FMT_YUV420P;"
            change(f"dlls/{name}.c", (old, old.replace("YUV420P", "YVU420P")))
        done.write_text(UNPACKED)
    if not (FFMPEG / "done").exists():
        shutil.rmtree(FFMPEG, ignore_errors=True)
        for tar, m in wine.members(wine.fetch(FFMPEG_DEB)):
            name = m.name.removeprefix(wine.USR)
            library = next((part for part in PARTS if name.startswith(f"lib/{part}.")), None)
            if m.isfile() and (library or name.startswith("include/")):
                target = FFMPEG / (f"lib/{library}" if library else name)
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(tar.extractfile(m).read())
        (FFMPEG / "done").write_text("")


def functions(file, kind):
    lines = run(tool("llvm-nm"), "-D", kind, file).splitlines()
    return {line.split()[-1].split("@")[0] for line in lines if " w " not in line and " v " not in line}


def trim(data, kept=(*PARTS, *SYSTEM, "libz.so.1", "ntdll.so"), unused=UNUSED):
    """Points a library to one empty library instead of those that are left out."""
    data = bytearray(data)
    segments = [struct.unpack_from("<IIQQQQQQ", data, struct.unpack_from("<Q", data, 32)[0] + 56 * i)
                for i in range(struct.unpack_from("<H", data, 56)[0])]

    def offset(address):
        return next(address - s[3] + s[2] for s in segments if s[0] == 1 and s[3] <= address < s[3] + s[5])

    start, size = next((s[2], s[5]) for s in segments if s[0] == 2)
    entries = [(at, *struct.unpack_from("<QQ", data, at)) for at in range(start, start + size, 16)]
    names = offset(next(value for _, tag, value in entries if tag == 5))

    def text(at):
        return bytes(data[names + at:data.index(b"\0", names + at)]).decode()

    stands = None
    for at, tag, value in entries:
        if tag == 0:
            break
        if tag == 1 and text(value) not in kept:
            if stands is None:
                old = text(value)
                assert len(old) >= len(unused), old
                data[names + value:names + value + len(old)] = unused.encode().ljust(len(old), b"\0")
                stands = value
            struct.pack_into("<Q", data, at + 8, stands)
        # Android checks the versions of functions against the names above, so it must not see them any more.
        elif tag in (0x6FFFFFF0, 0x6FFFFFFE, 0x6FFFFFFF):
            struct.pack_into("<QQ", data, at, 24, 0)
    return bytes(data).replace(wine.OLD_LIBRARIES, wine.LIBRARIES)


def ffmpeg():
    """Returns what the app gets of FFmpeg."""
    folder = ADDED / "lib"
    folder.mkdir(parents=True, exist_ok=True)
    system = pathlib.Path(tool("llvm-nm")).parents[1] / "sysroot/usr/lib/aarch64-linux-android/30"
    offered = set().union(*(functions(system / name, "--defined-only") for name in (*SYSTEM, "libz.so")))
    offered |= set().union(*(functions(FFMPEG / "lib" / part, "--defined-only") for part in PARTS))
    wanted = set().union(*(functions(FFMPEG / "lib" / part, "--undefined-only") for part in PARTS))
    # FFmpeg calls some of these while it looks for a format or a decoder, and all of them then say "not mine".
    lines = ["const char *gme_identify_header(void) { return \"\"; }"]
    lines += [f"long {name}(void) {{ return 0; }}" for name in sorted(wanted - offered - {"gme_identify_header"})]
    (WORK / "none.c").write_text("\n".join(lines) + "\n")
    wine.build([WORK / "none.c", "-shared", "-fPIC", "-fno-builtin", f"-Wl,-soname,{UNUSED}"], folder / UNUSED)
    for part in PARTS:
        (folder / part).write_bytes(trim((FFMPEG / "lib" / part).read_bytes()))
        run(tool("llvm-strip"), "--strip-debug", folder / part)
    return folder


def android_side(libraries):
    folder = ADDED / "lib/wine/aarch64-unix"
    folder.mkdir(parents=True, exist_ok=True)
    (WORK / "config.h").write_text("#define __WINE_CONFIG_H\n#define HAVE_FFMPEG 1\n#define HAVE_LIBAVCODEC_BSF_H 1\n")
    flags = ["--target=aarch64-linux-android30", "-O2", "-fPIC", "-fvisibility=hidden", "-fms-extensions", "-Wno-multichar",
             "-D__WINESRC__", "-DWINE_UNIX_LIB", "-DWINVER=0x0a00", "-D_WIN32_WINNT=0x0a00", f"-I{WORK}", f"-I{SOURCE / 'include'}",
             "-isystem", wine.HEADERS, "-isystem", wine.HEADERS / "windows", f"-I{FFMPEG / 'include'}"]
    names = [libraries / part for part in PARTS]
    for name, sources, more in (
        ("winegstreamer", [HERE / "video/video.c"], ["-Wall", "-Werror", "-Wno-unknown-pragmas", f"-I{SOURCE / 'dlls/winegstreamer'}"]),
        ("winedmo", [SOURCE / f"dlls/winedmo/{file}.c" for file in ("unixlib", "unix_demuxer", "unix_media_type")],
         ["-w", quickwait.WORK / "ntdll.so"]),
    ):
        target = folder / f"{name}.so"
        run(tool("clang"), *flags, *more, *sources, "-shared", "-s", f"-Wl,-soname,{name}.so", "-Wl,-z,max-page-size=16384",
            "-Wl,-rpath," + "x" * (len(wine.OLD_LIBRARIES) - 2), "-Wl,-z,defs", "-Wl,--enable-new-dtags", *names, "-o", target)
        data = trim(target.read_bytes())
        target.write_bytes(data.replace(b"\0" + b"x" * (len(wine.OLD_LIBRARIES) - 2) + b"\0", wine.LIBRARIES))


def newest(pattern):
    return sorted(pathlib.Path(os.environ["ProgramFiles(x86)"]).glob(pattern))[-1]


def windows_side(bits):
    cpu, target, folder, layer = (("x64", "x86_64", "x86_64-windows", "x64") if bits == 64 else ("x86", "i686", "i386-windows", "x86"))
    objects = WORK / f"windows{bits}"
    objects.mkdir(parents=True, exist_ok=True)
    flags = [f"--target={target}-pc-windows-msvc", "-O2", "-w", "-Werror=implicit-function-declaration", "-Werror=int-conversion",
             "-Werror=incompatible-pointer-types", "-nostdlibinc", "-fms-extensions", "-ffunction-sections", "-fno-stack-protector",
             "-D__WINESRC__", "-D__WINE_PE_BUILD", "-D_ACRTIMP=", "-D_MSVCR_VER=0", "-DWINVER=0x0a00", "-D_WIN32_WINNT=0x0a00",
             f"-I{SOURCE / 'include'}", "-isystem", wine.HEADERS / "msvcrt", "-isystem", wine.HEADERS / "windows"]
    if bits == 32:
        flags.append("-msse2")
    flags += [f"-I{HERE / 'video/pictures'}", f"-I{SOURCE / 'dlls/winegstreamer'}"]
    files = [SOURCE / f"{name}.c" for name in WINDOWS_SIDE] + [HERE / "video/register.c", HERE / "video/pictures.c"]

    def compiled(file):
        run(tool("clang"), *flags, "-c", file, "-o", objects / f"{file.stem}.obj")
        return objects / f"{file.stem}.obj"

    with cf.ThreadPoolExecutor(6) as pool:
        made = list(pool.map(compiled, files))
    (WORK / "exports.def").write_text(EXPORTS)
    kit = newest("Windows Kits/10/Lib/*/um")
    paths = [newest("Microsoft Visual Studio/*/*/VC/Tools/MSVC/*/lib") / cpu, kit / cpu, kit.parent / "ucrt" / cpu]
    link = [tool("ld.lld"), "-flavor", "link", "/nologo", f"/machine:{cpu}", "/opt:ref", "/opt:icf", *(f"/libpath:{p}" for p in paths)]
    dll = objects / "winegstreamer.dll"
    run(*link, "/dll", f"/def:{WORK / 'exports.def'}", f"/out:{dll}", *made, *(f"{name}.lib" for name in LIBRARIES),
        "/delayload:mfplat.dll", "/delayload:mf.dll")
    data = bytearray(dll.read_bytes())
    data[64:96] = b"Wine builtin DLL".ljust(32, b"\0")  # Wine only trusts its own libraries, which carry this mark.
    for place in (ADDED / "lib/wine" / folder, APP / "layers" / layer):
        place.mkdir(parents=True, exist_ok=True)
        (place / dll.name).write_bytes(data)

    run(tool("clang"), *flags, "-c", HERE / "video/addlibrary.c", "-o", objects / "addlibrary.obj")
    name = "addlibrary64.exe" if bits == 64 else "addlibrary.exe"
    run(*link, "/subsystem:console", "/entry:start", "/nodefaultlib", f"/out:{APP / 'engine' / name}", objects / "addlibrary.obj", "kernel32.lib", "ole32.lib")


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    unpack()
    with cf.ThreadPoolExecutor(3) as pool:
        jobs = [pool.submit(windows_side, 32), pool.submit(windows_side, 64), pool.submit(lambda: android_side(ffmpeg()))]
        for job in jobs:
            job.result()
    for file in sorted(ADDED.rglob("*")):
        if file.is_file():
            print(f"{file.stat().st_size >> 10:7} KB {file.relative_to(ADDED).as_posix()}")


if __name__ == "__main__":
    main()
