# AndroPC

An Android app for running Windows PC games. The app is written from scratch; the engine underneath is built on open-source parts such as Wine and Box64.

> **Early development: AndroPC does not run games yet.** The first target is GTA IV (32-bit, DirectX 9).

## Status: 0.2.4

| Part | State |
|---|---|
| Phone check: processor, memory, page size, graphics chip through Vulkan | Works |
| Game library: pick a folder, and the app finds the game's program | Works |
| Game analysis: 32 or 64-bit, DirectX version, anti-cheat | Works |
| Choice of graphics layer for the game and the phone | Works |
| Box64: runs a small x86_64 test program | Works, also on a Galaxy S24 Ultra |
| Wine with 32-bit support | On a Galaxy S24 Ultra it runs a 64-bit and a 32-bit Windows program; the 32-bit test stopped at error handling |
| Display, graphics, sound and input for games | Not started |

The interface is in English and Arabic.

On the Android emulator, which translates ARM64 code, Wine starts and then stops before it finishes creating its Windows folder. On a Galaxy S24 Ultra, 0.2.3 created that folder in 15 seconds and ran a 32-bit program: calculation, threads, files and the registry passed. Then the program hung when it caused an error on purpose, because of a bug in the packaged `wowbox64`. 0.2.4 has a newer one, built from source; it has not been tested on a phone yet.

## Requirements

- An ARM64 phone with Android 9 or later. The app's phone check tells you if yours is suitable.
- About 3 GB of free space for the Windows test, on top of the games themselves.
- Your own copy of each game. AndroPC does not include or download games.

## Trying it

1. Install the app and open **This phone**.
2. Scroll down and press **Test engine**, which checks Box64.
3. Press **Test Windows**. The first run unpacks Wine and can take a few minutes, so keep the app open.
4. If a test fails, press **Copy log** and include the log when you report it.

## Building

You need JDK 17, Python 3, Git Bash, and the Android SDK with NDK 27.1.12297006 and CMake 3.22.1. Set `ANDROID_HOME` to the SDK folder. The build has only been tried on Windows.

Prepare the engine first, in Git Bash. This is needed once, and again after a change in `engine`:

```bash
bash engine/build.sh
python -I engine/wine.py
```

Then build the app, in PowerShell:

```powershell
.\gradlew.bat :app:testDebugUnitTest :app:assembleDebug
```

The result is `app/build/outputs/apk/debug/app-debug.apk`.

The 32-bit Windows test program is already included. To rebuild it, run `engine\wintest\build.bat`, which needs Visual Studio with the C++ tools.

## Code layout

| Folder | Purpose |
|---|---|
| `engine` | Scripts that prepare Box64 and Wine, the program that starts Wine on Android (`winestart.c`), and the two test programs |
| `app/src/main/cpp` | Vulkan check (C++) |
| `app/src/main/java/com/andropc/app/device` | Phone report and verdict |
| `app/src/main/java/com/andropc/app/engine` | Runs PC programs through Box64 and Windows programs through Wine |
| `app/src/main/java/com/andropc/app/library` | Game folder scan and saved library |
| `app/src/main/java/com/andropc/app/pe` | Reads EXE and DLL files |
| `app/src/main/java/com/andropc/app/plan` | Chooses the parts for each game |
| `app/src/main/java/com/andropc/app/ui` | Screens |

## Third-party parts

- [Box64](https://github.com/ptitSeb/box64) 0.4.5 (MIT) translates x86_64 code to ARM64.
- [wowbox64](https://github.com/ptitSeb/box64/tree/1ae1ea7e1b17f6a82cfafd98f76ec03537239476/wine/wow64), also from Box64 (MIT), translates 32-bit programs inside Wine. `engine/wowbox64.py` builds it.
- Wine 11.16 from [Hangover](https://github.com/AndreRH/hangover) (LGPL 2.1 or later). It comes from [Termux packages](https://github.com/termux/termux-packages), together with Fontconfig, Expat, FreeType, libpng, zlib, bzip2 and Brotli.

`engine/wine.py` pins the exact packages and their checksums. It removes debug data and files games do not need, and changes built-in folder paths to AndroPC's own. It does not change Wine's code.

DXVK and VKD3D-Proton are planned for graphics.

AndroPC contains no code from Winlator, GameNative, DroidDeck, Bannerlator or BannerHub.
