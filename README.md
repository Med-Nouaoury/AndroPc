<img src="art/logo.png" width="128" alt="Playcrest: a robot's head that is also a window with four panes and a controller">

# Playcrest

*Called Playcrest up to version 0.4.0. The code still uses that name inside, so that updates install over older versions.*

An Android app for running Windows PC games. The app is written from scratch; the engine underneath is built on open-source parts such as Wine and Box64.

> **Early development.** The first game, GTA IV (32-bit, DirectX 9), starts and can be played on a Galaxy S24 Ultra. The first 64-bit game with DirectX 12, Red Dead Redemption, starts and can be played on that phone since 0.6.2. God of War, the first with DirectX 11, opens since 0.7.0 and can be played since 0.8.0.

The goal is an app that runs PC games in general, not a list of them. [Architecture and goal](docs/ARCHITECTURE.md) says how, in which order, and what stays out of reach.

## Status: 0.8.0

| Part | State |
|---|---|
| Phone check: processor, memory, page size, graphics chip through Vulkan | Works |
| Game library: pick a folder, and the app finds the game's program and its icon | Works |
| Settings for all games and for each game | Every page opens and saves on the Android emulator, and those tried on a Galaxy S24 Ultra open too. What each choice does to a game has not been checked, apart from the usual values |
| Game analysis: 32 or 64-bit, DirectX version, anti-cheat | Works |
| Choice of graphics layer for the game and the phone | Works |
| **Check everything**, under This phone: one answer for each thing that games need | Passes on a Galaxy S24 Ultra |
| Settings by themselves: the app finds out what a game was made with, and sets what that engine needs | Works on sample folders. Unity, Unreal, Godot, GameMaker, RPG Maker, Ren'Py and XNA are recognised; no game of theirs has been played yet |
| Picture size by itself: smaller from the first start for heavy games and slower graphics chips, and one or two sizes up or down after 90 seconds of play. Smaller pictures are drawn larger with clear edges | Works in tests of the code. The smaller picture was seen with one game on a Galaxy S24 Ultra |
| Translated code of 64-bit games is kept for the next start, by a newer FEX. The app first checks that it works on the phone, and otherwise uses the older one | Works on a Galaxy S24 Ultra. In the app's test program, kept code was ready about four times as fast. How much smoother it makes a game has not been measured |
| Steady speed: while a heavy game runs, the app holds it at 40, or at 30 if that is too much, then tries lighter shading for half a minute, and keeps that only if it made the pictures faster. The next start begins with what it learned | Works in God of War on a Galaxy S24 Ultra: it held the game at 30 and found that lighter shading saves too little there |
| Smooth motion: the app adds one picture of its own between every two of the game, while the screen has time for them. The number bar shows both, like 30 → 60 | Works in God of War on a Galaxy S24 Ultra, 30 → 60. In a still scene it cost the graphics chip nothing that could be measured |
| Lighter shading of solid things, as an option for heavy games of every kind | Right to the pixel with DirectX 11 and 12 test programs on a PC. In God of War's first menu it saved 1 to 4%, which is next to nothing. Other games have not been measured |
| Less work for the graphics chip in every DirectX game, and faster memory for what games write into it (see [the architecture](docs/ARCHITECTURE.md#speed-for-heavy-games)) | In the app's test program on a Galaxy S24 Ultra, 64-bit programs write into graphics memory at about 12,400 MB per second instead of 26. The rest has not been measured on its own |
| **Measure**, under This phone: how fast the engine is, in numbers, without a game | Works on a Galaxy S24 Ultra |
| A start that repairs itself: installs missing libraries from the game's own folder, and tries another way after a crash | Works on the Android emulator with sample programs. No real game has needed it yet |
| Box64: runs a small x86_64 test program | Works, also on a Galaxy S24 Ultra |
| Wine with 32-bit programs, translated by Box64 | Works on a Galaxy S24 Ultra |
| Wine with 64-bit programs, translated by FEX | The app's test program works on a Galaxy S24 Ultra. FEX does not report a division by zero, which Windows would. Since 0.6.1 it also starts programs with long names at the top of a game's folder, see `closeTranslatorSettings` in `Windows.kt`. It cannot yet run code from shared memory (`MapViewOfFile` with `FILE_MAP_EXECUTE`) |
| GTA IV | On a Galaxy S24 Ultra it opens, loads saved games, and can be played. At 1950x900 its menus reach 120 pictures per second, and a room in the first flat about 90 on a cool phone. In seven minutes of real play with a limit of 60, a cooler on the phone and Medium shadows, it averaged 52: most of the time 50 to 60, at worst 37. A hot phone slows its graphics chip, and the game with it |
| Red Dead Redemption (64-bit, DirectX 12) | On a Galaxy S24 Ultra it opens and its first mission can be played. At 1950x900 it averaged 37 pictures per second in the first four minutes, with the graphics chip as the limit. Longer play has not been checked |
| God of War (64-bit, DirectX 11) | On a Galaxy S24 Ultra it can be played. With a picture of 600 rows it averaged 27 pictures per second in 15 minutes of real play without a cable: 30 in the first three minutes, 24 in the last one, when the warm phone had slowed its graphics chip. Before the last changes to memory, it fell below 10 within three minutes. It has crashed at the start a few times; the app then starts it again by itself. Nothing was made for this game |
| Display, touch controls and DirectX 9 for games | Work in GTA IV on a Galaxy S24 Ultra. The picture fills the screen |
| DirectX 11 and 12 | The app's test program draws, calculates and checks its own picture on a Galaxy S24 Ultra. Red Dead Redemption runs with DirectX 12. God of War runs with DirectX 11 |
| DirectX 12 games with buffers larger than the graphics chip reaches in its usual way: the app notices them at the start and switches to a slower way that reaches everything | Noticing them works with a test program on a PC. Not tried on a phone or in a game yet |
| DirectX 7 (DirectDraw), 8 and 10, OpenGL | The app's test programs draw on a Galaxy S24 Ultra. No game has been played |
| Ordinary windows, such as messages and launchers | Shown on the screen: a tap clicks, a long press is the right button. Tried with a sample program on the Android emulator, not yet with a real launcher on a phone |
| Typing into Windows programs, with Android's keyboard or a real one | Works on the Android emulator with a sample program, in Latin and Arabic letters. Not yet tried with Wine on a phone |
| Setup programs (`setup.exe`, `.msi`), and the installed game in the library | Works on the Android emulator with a sample setup program. No real one has been tried yet |
| Videos in games, .NET, secure connections | The app's test programs pass on a Galaxy S24 Ultra, in 32 and 64 bits |
| Sound | Plays on a Galaxy S24 Ultra; how it sounds during a game has not been checked |
| Xbox controller on the screen | Works in GTA IV: both sticks, the cross, A, B, Y and Menu were tried. Aiming and shooting with the triggers has not been checked |
| Bluetooth and USB controllers | A pretend Xbox controller works on the Android emulator: buttons, sticks, triggers, and the menu. No real one has been tried yet |
| Controllers in games that do not use XInput (DirectInput, raw input) | Built. The driver passes its own test on the Android emulator, without Wine. Not yet tried in Wine on a phone |
| Vibration | Shakes the phone on the Android emulator. Not yet tried with a game or a real controller |

The interface is in English and Arabic.

The **Play** button starts 32-bit and 64-bit programs that use DirectDraw, DirectX 8 to 12, OpenGL or Vulkan, on Adreno chips. DirectX 12 needs a 64-bit program. Wine cannot run on the Android emulator, so games can only be tested on a phone.

### The Windows screen

Wine has no display driver on Android, and then offers games a fixed list of sizes that ends at 1024x768 with 60 pictures per second. Playcrest builds that part of Wine with a list of its own (`engine/win32u`), so that the Windows screen has the shape chosen in the settings and the phone's refresh rate.

A game can set all the usual PC sizes. Games from the time of DirectX 9 see only two small ones and the chosen one, because many of them remember a size by its place in the list. The same part shows ordinary Windows windows and OpenGL pictures.

### What makes GTA IV faster

With a wide picture the graphics chip is the limit, not the processor. These were measured in one view of GTA IV on a Galaxy S24 Ultra, with the graphics chip at about the same speed (629 MHz):

| Picture | Shadows in the game's menu | Pictures per second |
|---|---|---|
| 1950x900 | Medium | 47 |
| 1560x720 | Medium | 57 |
| 1560x720 | High | 46 |

So set **Shadow Quality** to Medium under **Graphics** in the game's menu, and leave Night Shadows off. Drawing in tiles was about 10% slower than drawing straight to memory, and weaker texture filtering made no difference, so neither is used unless you choose it.

Returning from functions is faster since 0.4.1: Box64 goes straight back to the caller instead of looking the place up in a table (`BOX64_DYNAREC_CALLRET=1`). The game has a speed test of its own, under **Graphics**, that always drives the same street. At 1950x900 without a limit of 60 its average was 58 and 60 before, and 63 to 65 after, in four runs. Three of those four also tried one more setting, which Playcrest does not use.

What is left is the graphics chip. During play it was 97 to 99% busy, and after a few minutes the phone held it at 629 MHz because of heat. A cooler helps most next to the cameras; in the middle of the back it cools the battery instead.

### How threads wait

A game's threads wait for each other thousands of times per second. Wine asks a separate process, its server, each time. Newer PC kernels have a device for this (`/dev/ntsync`), but Android does not. Playcrest changes Wine so that these objects live in memory shared by all programs, and a thread calls the kernel only when it really has to sleep (`engine/quickwait.h`). On a Galaxy S24 Ultra, the same room in GTA IV went from about 31 to about 60 pictures per second, and over a run of several minutes the server's use of the processor fell from about 40% to about 2% of one core. To compare, put `ANDROPC_SLOW_WAIT=1` in the settings file described under Building.

### How files are found

Windows does not tell large and small letters apart in file names, but Android does. So for every name that is not there exactly as written, Wine reads the whole folder. God of War, set to an NVIDIA card, asked 570 times per second for a library that does not exist, and each time Wine read the 800 names of Windows' own folder twice. Playcrest keeps a folder's names after reading them once and reads them again only when the folder has changed (`engine/quicknames.h`). In one view of the game that took about 14% off the processor's work for a picture.

### How pictures reach the screen

The panel of a phone stands upright, so Android turns every picture of a game by a quarter. The display hardware cannot do that for ordinary pictures, and Android then has the graphics chip draw the whole screen once more, up to 60 times per second. Playcrest draws the picture turned already, and the display hardware does the rest, including stretching it. In the main menu of God of War that took 3 to 5% off the graphics chip's work with smooth motion on, and about 2% with it off.

## Requirements

- An ARM64 phone with Android 11 or later, and an Adreno graphics chip for games. The app's phone check tells you if yours is suitable.
- About 3 GB of free space for the Windows test, on top of the games themselves.
- Your own copy of each game. Playcrest does not include or download games.

## Trying it

1. Install the app and open **This phone**.
2. Scroll down and press **Test engine**, which checks Box64.
3. Press **Test Windows**. It runs a 32-bit and a 64-bit program. The first run unpacks Wine and can take a few minutes, so keep the app open.
4. Press **Test graphics**. A turning triangle should appear three times, drawn with DirectX 9, 11 and 12, with a soft tone at the start. **Check everything** goes through all kinds of games and says what works on your phone.
5. For a game, add its folder in **Library** and press **Play**. Playcrest asks once for access to all files, because Windows programs open the game's files by path.
   If you have a setup program instead of a game's folder, choose **Setup file** there and answer it like on a PC. The game is in the library when it is done. Its files are inside Playcrest, so removing the app, or the game from the library, deletes them.
6. If a game shows nothing, press **Stop**. The log then lists the texts of its hidden windows, such as error messages.
7. If something fails, press **Copy log** and include the log when you report it.

## Settings

**Settings** holds the values for all games. **Game settings** on a game's page gives that game its own. Changes count from the next start of the game, except for the controls and the numbers, which can also be changed while playing: press Back, or the button with sliders under the bar.

| Page | What can be set |
|---|---|
| Picture | Resolution from 600 to 1080 rows; full screen, 16:9 or 4:3; a limit of 30, 40, 60, 90 or 120 pictures per second; steady speed; smooth motion |
| Graphics | Texture filtering and sharpness, half-precision effects, lighter shading, tile rendering, quick reaction, the graphics card and the version of Windows that games see, the graphics driver, DXVK or WineD3D, and how many threads prepare shaders |
| Memory | The largest size of textures, video memory, graphics memory at once or only when it is used, the PC memory that games see, and whether unused memory moves into a file |
| Processor | Safe, balanced or fast translation, or Box64's switches one by one. FEX, which translates 64-bit games, has fewer switches and gets the nearest ones. Which of two FEX versions, and how many of the processor's cores |
| Sound | Volume, and how much sound is prepared ahead |
| Controls | Xbox controller or keyboard and mouse; the size and opacity of the buttons, look speed, vibration |
| Performance numbers | Everything, only pictures per second, or nothing |
| Advanced | Extra variables for Wine, Box64, FEX, DXVK and VKD3D-Proton, and a way back to the usual values |

The usual values are the ones GTA IV was measured with. There are also pages for storage, the language and the open-source parts.

## Touch controls

Games see an Xbox controller: two sticks, the cross, A, B, X and Y, the bumpers LB and RB, the triggers LT and RT, View and Menu. **LS** and **RS** press a stick down. Dragging on the picture moves the mouse, and so does dragging a finger that holds a trigger. 
The app keeps the state of up to four controllers in a small file that Windows shares. Two parts read it: a library in place of XInput (`engine/gamepad`), and Wine's controller driver (`engine/winebus`) for games that ask DirectInput or raw input instead. When a game wants a controller to shake, that goes back the same way.

**Real controllers** on USB or Bluetooth work from the first button you press. The first one takes the place of the buttons on the screen, which come back when it is gone, and up to three more are other players. The button with the maker's sign opens the menu.

The bar at the top shows pictures per second, how busy the processor and the graphics chip are, how close the heat is to making Android slow the phone down (HEAT, lower is faster), and the battery's charge. A tap leaves only the first number, and another tap brings the rest back.

For games that know no controller, choose **Keyboard and mouse** in the menu that opens while playing. There the stick is W, A, S and D, and a short tap on the picture clicks the left button. A real controller then presses keys and moves the mouse. **•••** changes the right side to the numbers, the number pad and the less common keys.

**Typing:** in ordinary windows, press the button with the keyboard at the top. In a game, choose **Keyboard** in the menu. The picture moves up, so that the place you last tapped stays in sight.

| GTA IV | Keys |
|---|---|
| Phone | ↑ takes it out, the arrows choose, Enter accepts, ⌫ goes back or hangs up |
| On foot | Shift runs, Space jumps, Ctrl crouches, Q takes cover, E acts, F enters a car, R reloads |
| Weapons | Right aims, Left shoots, Wheel changes the weapon or zooms |
| In a car | Space is the handbrake, G the horn, H the headlights, Wheel the radio station |
| Camera | V changes the view, C looks behind, Caps (under •••) is the cinematic camera |
| Helicopter | The stick, and Num 8, 2, 4 and 6 under ••• |

## Building

You need JDK 17, Python 3.14, Git Bash, and the Android SDK with NDK 27.1.12297006 and CMake 3.22.1. Set `ANDROID_HOME` to the SDK folder. The build has only been tried on Windows.

Prepare the engine first, in Git Bash. This is needed once, and again after a change in `engine`:

```bash
bash engine/build.sh
python -I engine/wine.py
```

`wine.py` also calls the other scripts. After a change in one part, its own script is enough:

| Script | What it prepares |
|---|---|
| `quickwait.py` | Wine's quick waiting, from `quickwait.h`, its quick search for file names, from `quicknames.h`, and the return of freed memory to Android, from `giveback.h`. `quickwait_test.c`, `quicknames_test.c` and `giveback_test.c` check them with many threads; run them on a phone |
| `win32u.py` | Wine's screen, windows and OpenGL, from `win32u` |
| `opengl.py`, `video.py`, `secure.py` | OpenGL, video playback and secure connections |
| `winebus.py` | Wine's controller driver, from `winebus`. `bustest.py` builds a test of it that needs no Wine |
| `dotnet.py` | .NET |
| `wowbox64.py` | The translator for 32-bit programs |
| `native.py` | DXVK and VKD3D-Proton for 64-bit games, built for ARM processors. Downloads a compiler, about 190 MB |
| `turnip.py` | The graphics driver for Adreno chips, with small textures in less memory, and with memory that is only given when a game touches it, from `later.h`. `later_test.c` checks that part on Android without such a chip. Its first lines say which two files to download by hand |

After `win32u.py`, `winebus.py`, `opengl.py`, `video.py` or `secure.py`, run `python -I engine/added.py`, which packs their results for the app.

Then build the app, in PowerShell:

```powershell
.\gradlew.bat :app:testDebugUnitTest :app:assembleDebug
```

The result is `app/build/outputs/apk/debug/app-debug.apk`.

The small Windows programs are already included: the tests, one that reads the texts of windows, and the controller library. To rebuild them, run `build.bat` in `engine\wintest`, `engine\needs`, `engine\gfxtest`, `engine\gfxtest64`, `engine\speedtest`, `engine\wintext` and `engine\gamepad`, which need Visual Studio with the C++ tools. `gfxtest64.exe 11` and `gfxtest64.exe 12` also run on a PC, where they show what the phone should do.

To look for a fault in a game, add variables under **Advanced** in the settings. A debug build also reads `files/home/settings.txt` in the app's private folder. Each line sets a variable, such as `WINEDEBUG=err+all,+seh`, and `WHOLE_LOG=<file>` saves everything the game prints.

## Code layout

| Folder | Purpose |
|---|---|
| `engine` | Scripts that prepare Box64 and Wine, the program that starts Wine on Android (`winestart.c`), quick waiting (`quickwait.h`), the controller library (`gamepad`), the controller driver (`winebus`), and the test programs |
| `app/src/main/cpp` | Vulkan check, the Vulkan and sound libraries that Wine uses (`windows_vulkan.cpp`, `windows_audio.cpp`), the screen that shows its pictures (`screen.cpp`), what draws them larger (`sharp_scaler.cpp`), and what makes the pictures in between (`between.cpp`) |
| `app/src/main/java/com/andropc/app/device` | Phone report and verdict |
| `app/src/main/java/com/andropc/app/engine` | Runs PC programs through Box64 and Windows programs through Wine |
| `app/src/main/java/com/andropc/app/library` | Game folder scan and saved library |
| `app/src/main/java/com/andropc/app/pe` | Reads EXE and DLL files |
| `app/src/main/java/com/andropc/app/plan` | Chooses the parts for each game |
| `app/src/main/java/com/andropc/app/play` | Shows a running game and passes touches to it |
| `app/src/main/java/com/andropc/app/ui` | Screens |

## Third-party parts

- [Box64](https://github.com/ptitSeb/box64) 0.4.5 (MIT) translates x86_64 code to ARM64.
- [wowbox64](https://github.com/ptitSeb/box64/tree/1ae1ea7e1b17f6a82cfafd98f76ec03537239476/wine/wow64), also from Box64 (MIT), translates 32-bit programs inside Wine. `engine/wowbox64.py` builds it.
- [Mesa's Turnip](https://docs.mesa3d.org/drivers/freedreno.html) (MIT) is the Vulkan driver for Adreno chips. The app has it twice: built by `engine/turnip.py` with small changes of its own, and as packaged by Termux together with the libraries it needs, for phones or games on which the first one fails. Mesa's [Zink](https://docs.mesa3d.org/drivers/zink.html) turns OpenGL into Vulkan.
- [Wine Mono](https://gitlab.winehq.org/mono/wine-mono) 11.3.0 (MIT, LGPL 2.1 and others) runs .NET Framework programs.
- [FFmpeg](https://ffmpeg.org) (GPL 3 or later in this build) plays videos, and [GnuTLS](https://www.gnutls.org) 3.8.14 (LGPL 2.1 or later) opens secure connections. Both are packaged by Termux, with the libraries they need.
- [FEX](https://github.com/FEX-Emu/FEX) (MIT) translates 64-bit programs inside Wine. There are two versions: FEX 2612.1 from [Hangover 12.0-rc3](https://github.com/AndreRH/hangover/releases/tag/hangover-12.0-rc3), and FEX 2608 from Hangover 11.16, packaged by Termux, for phones or games on which the newer one fails. `engine/fex.py` packs both, with a small helper of our own.
- [DXVK](https://github.com/doitsujin/dxvk) 3.2.1 (zlib license) turns DirectX 8 to 11 into Vulkan. For 64-bit games `engine/native.py` builds it, and VKD3D-Proton, for ARM processors with [llvm-mingw](https://github.com/mstorsjo/llvm-mingw). That DXVK is an altered version: `engine/native/dxvk.patch` changes how it keeps finished shaders.
- [Snapdragon Game Super Resolution 1](https://github.com/SnapdragonStudios/snapdragon-gsr) (BSD 3-Clause) draws small pictures larger with clear edges.
- [VKD3D-Proton](https://github.com/HansKristian-Work/vkd3d-proton/tree/v3.2) 3.2 (LGPL 2.1 or later) turns DirectX 12 into Vulkan.
- Wine 11.16 from [Hangover](https://github.com/AndreRH/hangover) (LGPL 2.1 or later). `engine/quickwait.py`, `engine/win32u.py`, `engine/win32u` and `engine/video` hold Playcrest's changes and additions to its source, under the same licence, and `engine/wine.py` changes paths in the packaged files. It comes from [Termux packages](https://github.com/termux/termux-packages), together with Fontconfig, Expat, FreeType, libpng, zlib, bzip2 and Brotli.

`engine/wine.py` pins the exact packages and their checksums. It removes debug data and files games do not need, and changes built-in folder paths to Playcrest's own.

Playcrest uses the internet only when a program inside Windows asks for it.

Playcrest contains no code from Winlator, GameNative, DroidDeck, Bannerlator or BannerHub.

The Android robot is reproduced or modified from work created and shared by Google and used according to terms described in the [Creative Commons 3.0 Attribution License](https://creativecommons.org/licenses/by/3.0/). Android is a trademark of Google LLC. Windows is a trademark of the Microsoft group of companies. Playcrest is not made or endorsed by either.
