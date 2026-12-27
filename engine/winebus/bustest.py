"""Builds bustest, which checks the controller driver without Wine, for the processor of a device: x86_64 or aarch64.

Run: python -I engine/winebus/bustest.py x86_64       (after winebus.py)
Then: adb push engine/build/winebus/bustest /data/local/tmp, and run it there with an empty folder.
"""
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE.parent))
from winesource import CLANG  # noqa: E402

WORK = HERE.parent / "build/winebus"


def main():
    folder = WORK / "source/dlls/winebus.sys"
    shutil.copyfile(HERE / "bustest.c", folder / "bustest.c")
    try:
        subprocess.run([
            CLANG, f"--target={sys.argv[1]}-linux-android30", "-O1", "-g0", "-w", "-Werror=implicit-function-declaration", "-include", "stdarg.h",
            "-include", "fcntl.h", "-include", "sys/mman.h", "-include", "sys/syscall.h", "-include", "linux/futex.h", "-Wl,-z,max-page-size=16384",
            f"-I{folder}", f"-I{WORK / 'source/include'}", "-D__WINESRC__", "-DWINE_UNIX_LIB",
            *(str(folder / f"{name}.c") for name in ("bus_sdl", "bus_udev", "bus_iohid", "hid", "unixlib", "bustest")),
            "-o", str(WORK / "bustest")], check=True)
    finally:
        (folder / "bustest.c").unlink()


if __name__ == "__main__":
    main()
