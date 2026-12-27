"""Builds winebus.so, the part of Wine that finds controllers, changed so that it gets them from the app.

Creates engine/build/added/lib/wine/aarch64-unix/winebus.so, which added.py packs. wine.py runs this too.
Run: python -I engine/winebus.py
"""
import pathlib
import shutil
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.append(str(HERE))
from winesource import WineSource  # noqa: E402

WORK = HERE / "build/winebus"
TARGET = HERE / "build/added/lib/wine/aarch64-unix/winebus.so"
FOLDER = "dlls/winebus.sys/"
NEEDED = rf"include/|{FOLDER}|dlls/ntdll/\w+\.h$"


def main():
    source = WineSource(WORK, NEEDED)
    source.configure()
    folder = source.path / FOLDER
    shutil.copyfile(HERE / "winebus/pads.c", folder / "bus_sdl.c")
    shutil.copyfile(HERE.parent / "app/src/main/cpp/pads.h", folder / "pads.h")
    (folder / "main.c").unlink()  # belongs to the Windows half of the driver
    source.compile(FOLDER, ["-fPIC", "-DWINE_UNIX_LIB"],
                   ["-shared", "-Wl,-Bsymbolic", "-Wl,-soname,winebus.so", str(HERE / "build/quickwait/ntdll.so")], "winebus.so")
    TARGET.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(WORK / "winebus.so", TARGET)
    print("winebus.so", TARGET.stat().st_size)


if __name__ == "__main__":
    main()
