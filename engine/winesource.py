"""Builds changed parts of Wine for Android, from the source that the packaged Wine 11.16 was built from.

quickwait.py, win32u.py and winebus.py use this.
"""
import concurrent.futures as cf
import glob
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request

HERE = pathlib.Path(__file__).resolve().parent
ARCHIVE = HERE / "build/quickwait/wine.tar.gz"
VERSION = "11.16"
URL = f"https://github.com/AndreRH/wine/archive/refs/tags/hangover-{VERSION}.tar.gz"
DIGEST = "21e4dd77a9d1d4897194d5751e03a5fc6cdec4390889ad6a652b87d05aa0bb4d"


def tool(name):
    sdk = os.environ.get("ANDROID_HOME") or os.path.join(os.environ["LOCALAPPDATA"], "Android", "Sdk")
    return sorted(glob.glob(sdk + "/ndk/*/toolchains/llvm/prebuilt/*/bin/" + name))[-1]


CLANG = tool("clang.exe") if os.name == "nt" else tool("clang")
TARGET = "--target=aarch64-linux-android30"


def archive():
    """The whole source, downloaded once."""
    if not ARCHIVE.exists():
        ARCHIVE.parent.mkdir(parents=True, exist_ok=True)
        ARCHIVE.write_bytes(urllib.request.urlopen(URL, timeout=100).read())
    if hashlib.sha256(ARCHIVE.read_bytes()).hexdigest() != DIGEST:
        ARCHIVE.unlink()
        sys.exit("wrong checksum: Wine's source")
    return ARCHIVE


def compiles(text):
    return not subprocess.run([CLANG, TARGET, "-D_GNU_SOURCE", "-Werror", "-fsyntax-only", "-xc", "-"], input=text,
                              text=True, capture_output=True).returncode


MEMBERS = {  # setting: (header, struct, member)
    "HAVE_SIGINFO_T_SI_FD": ("signal.h", "siginfo_t", "si_fd"),
    "HAVE_SG_IO_HDR_T_INTERFACE_ID": ("scsi/sg.h", "sg_io_hdr_t", "interface_id"),
    "HAVE_STRUCT_MTGET_MT_BLKSIZ": ("sys/mtio.h", "struct mtget", "mt_blksiz"),
    "HAVE_STRUCT_MTGET_MT_GSTAT": ("sys/mtio.h", "struct mtget", "mt_gstat"),
    "HAVE_STRUCT_MTGET_MT_BLKNO": ("sys/mtio.h", "struct mtget", "mt_blkno"),
    "HAVE_STRUCT_IN6_PKTINFO_IPI6_ADDR": ("netinet/in.h", "struct in6_pktinfo", "ipi6_addr"),
    "HAVE_STRUCT_SOCKADDR_IN6_SIN6_SCOPE_ID": ("netinet/in.h", "struct sockaddr_in6", "sin6_scope_id"),
    "HAVE_STRUCT_SOCKADDR_UN_SUN_LEN": ("sys/un.h", "struct sockaddr_un", "sun_len"),
    "HAVE_STRUCT_SYSINFO_MEM_UNIT": ("sys/sysinfo.h", "struct sysinfo", "mem_unit"),
    "HAVE_STRUCT_SYSINFO_TOTALRAM": ("sys/sysinfo.h", "struct sysinfo", "totalram"),
    **{f"HAVE_STRUCT_STAT_{m.upper()}": ("sys/stat.h", "struct stat", m) for m in (
        "st_atim", "st_mtim", "st_ctim", "st_birthtim", "st_birthtime", "st_atimespec", "st_mtimespec",
        "st_ctimespec", "st_birthtimespec", "__st_birthtim", "__st_birthtime")},
}
# Compiler builtins; and headers that Wine's configure would find but the packaged build leaves out.
YES = {"HAVE___CLEAR_CACHE", "HAVE_CLOCK_GETTIME", "HAVE_SCHED_SETAFFINITY"}
NO = {"HAVE_LINUX_NTSYNC_H", "HAVE_LINUX_USERFAULTFD_H", "HAVE_SYS_INOTIFY_H", "HAVE_WINE_PRELOADER"}


class WineSource:
    """The parts of Wine's source whose names match [needed], unpacked again in [work] each time."""

    def __init__(self, work, needed):
        self.work = work
        self.path = work / "source"
        archive()
        shutil.rmtree(self.path, ignore_errors=True)
        with tarfile.open(ARCHIVE) as tar:
            for m in tar:
                name = m.name.partition("/")[2]
                if m.isfile() and re.match(needed, name):
                    target = self.path / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(tar.extractfile(m).read())

    def read(self, name):
        return (self.path / name).read_text(encoding="utf-8")

    def write(self, name, text):
        (self.path / name).write_text(text, encoding="utf-8", newline="\n")

    def change(self, name, *pairs):
        text = self.read(name)
        for old, new in pairs:
            assert text.count(old) == 1, (name, old, text.count(old))
            text = text.replace(old, new)
        self.write(name, text)

    def between(self, name, start, end, new):
        text = self.read(name)
        assert text.count(start) == 1 and text.count(end) == 1, name
        self.write(name, text[:text.index(start) + len(start)] + "\n" + new + "\n" + text[text.index(end):])

    def configure(self, *more):
        """Finds out what Android offers, as Wine's own configure script does on Linux. [more] are lines to add."""
        text = self.read("include/config.h.in")
        names = re.findall(r"^#undef (\w+)$", text, re.M)
        headers = dict((m[1], m[0]) for m in re.findall(r"Define to 1 if you have the <([^>]+)> header file[^*]*\*/\n#undef (\w+)", text))
        functions = dict((m[1], m[0]) for m in re.findall(r"Define to 1 if you have the `?'?(\w+)' function[^*]*\*/\n#undef (\w+)", text))
        root = pathlib.Path(CLANG).parents[1] / "sysroot/usr/lib/aarch64-linux-android/30"
        known = set()
        for library in ("libc.so", "libm.so", "libdl.so"):
            out = subprocess.run([tool("llvm-nm*"), "-D", "--defined-only", str(root / library)], capture_output=True, text=True, check=True).stdout
            known |= {line.split()[-1].split("@")[0] for line in out.splitlines()}
        probe = "".join(f"#if __has_include(<{h}>)\nfound {n}\n#endif\n" for n, h in headers.items())
        out = subprocess.run([CLANG, TARGET, "-E", "-P", "-xc", "-"], input=probe, text=True, capture_output=True, check=True).stdout
        have = set(re.findall(r"^found (\w+)$", out, re.M)) | YES | {n for n, f in functions.items() if f in known}
        with cf.ThreadPoolExecutor(6) as pool:
            tests = {n: pool.submit(compiles, f"#include <stddef.h>\n#include <sys/types.h>\n#include <{h}>\nstatic {s} x; void *f(void) {{ return (void *)&x.{m}; }}\n")
                     for n, (h, s, m) in MEMBERS.items()}
            have |= {n for n, t in tests.items() if t.result()}
        have -= NO
        lines = [f"#define {n} 1" for n in names if n in have]
        lines += ['#define EXEEXT ""', '#define PACKAGE_NAME "Wine"', f'#define PACKAGE_VERSION "{VERSION}"',
                  f'#define PACKAGE_STRING "Wine {VERSION}"', "#define _GNU_SOURCE 1", "#define MAJOR_IN_SYSMACROS 1", *more]
        self.write("include/config.h", "#define __WINE_CONFIG_H\n" + "\n".join(lines) + "\n")
        print(len(lines), "settings")

    def compile(self, folder, flags, link, target):
        """Builds every C file in [folder] and the folders in it."""
        root = self.path / folder
        sources = sorted(p for p in root.rglob("*.c") if "tests" not in p.relative_to(root).parts)
        objects = self.work / "objects" / target
        shutil.rmtree(objects, ignore_errors=True)
        objects.mkdir(parents=True)
        common = [CLANG, TARGET, "-O2", "-g0", "-pipe", "-fvisibility=hidden", "-fno-stack-protector", "-fno-strict-aliasing",
                  "-include", "stdarg.h", "-w", "-Werror=implicit-function-declaration", "-Werror=int-conversion", "-Werror=incompatible-pointer-types",
                  f"-I{root}", f"-I{self.path / 'dlls/ntdll'}", f"-I{self.path / 'include'}", "-D__WINESRC__", *flags]

        def one(source):
            result = subprocess.run([*common, "-c", str(source), "-o",
                                     str(objects / ("-".join(source.relative_to(root).with_suffix(".o").parts)))], capture_output=True, text=True)
            return result.stderr if result.returncode else ""

        with cf.ThreadPoolExecutor(6) as pool:
            errors = [e for e in pool.map(one, sources) if e]
        if errors:
            sys.exit("\n".join(e[:1500] for e in errors[:8]) + f"\n{len(errors)} files failed")
        subprocess.run([CLANG, TARGET, *link, "-s", "-Wl,-z,defs", "-Wl,-z,max-page-size=16384", "-Wl,--rosegment",
                        *map(str, sorted(objects.glob("*.o"))), "-ldl", "-lm", "-o", str(self.work / target)], check=True)
