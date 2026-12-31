# Architecture and goal

This page says what Playcrest is trying to become, how its parts fit together, and in which order they are built. It is written for the people who work on it. What works today is in the [README](../README.md).

## Goal

A player picks the folder of a PC game or its setup program, presses **Play**, and plays. No settings to look up, and no work in Playcrest for that one game.

**At least 90% of PC games** is the target. To make that a number that can be measured:

- *PC games* are games for Windows as sold on Steam and GOG, chosen at random. Not a list of games known to work.
- *Works* means: it starts with the usual settings, reaches the point where the player is in control, and does so for ten minutes with picture, sound and controls.
- *Speed is a separate number*: the share of those games that also hold 30 pictures per second.
- *The phone* has an Adreno 7xx chip or newer and about 12 GB of memory.

A sample gives a range, not a point. If 90% truly work, 50 random games will usually show between 82 and 98%, and 100 games between 84 and 96%. So a claim of 90% needs a sample, its size and its date next to it. **No such sample has been measured yet.** Two games have been played, GTA IV and Red Dead Redemption, and a third, God of War, was seen in its first scene.

## What stays out of reach

| Limit | Why |
|---|---|
| Online games with anti-cheat in the Windows kernel | It needs a real Windows kernel, and its makers decide who may play. The app says so before the start |
| VR games | No headset |
| Some copy protection | It checks for a real PC. Playcrest does not work around protection, and nothing in it is made for altered copies |
| The heaviest recent games | A phone has a small part of the power and memory bandwidth of the PCs they are made for. Some will start and be too slow |
| Phones without an Adreno chip | The Vulkan driver used here is only for Adreno. Others need another way, see the order below |

The first three are left out of the sample. The last two are not: they count as they turn out.

## Rules

1. **Fix the category, not the game.** A fault seen in one game is described by what the game asked Windows for. The fix goes where that request is answered, so that every game asking the same gets the same answer.
2. **No list of games in the code.** The app may decide by what it finds in a game's files (engine, processor type, libraries) or by what happened in a run. It may not decide by a game's name.
3. **Games check the design, they do not make it.** A test program for the behaviour comes first. It must pass on real Windows, then in Playcrest. The game is the last check.
4. **Every automatic choice can be seen and undone.** The game's page lists what the app set and why. The player's own choice always wins.
5. **Say what was measured.** "Works" is written only for what ran on a phone.

## Layers

```
 Library        finds the program, engine, libraries, DirectX version        library, pe
 Plan           says what can start, and what to warn about                  plan
 Preparation    installs what the game lacks, from the game's own folder     plan/LibraryCheck, engine/Windows
 Settings       player's choice > learned for this game > engine > usual     play/PlayOptions, play/AutoSetting
 Run            Wine, with the pictures, sound and controls of the phone     engine, cpp
 Conductor      changes a running game, and keeps what helps                 play/Conductor, cpp/live.h
 Diagnosis      reads the log and names the reason for a failure             plan/Problem
 Recovery       picks the next way, starts again, remembers what worked      play/Recovery
```

Below **Run** are the parts from other projects, each of which can be replaced without touching the others:

| Task | 32-bit programs | 64-bit programs |
|---|---|---|
| Processor | Box64 inside Wine | FEX inside Wine |
| Windows | Wine | Wine |
| DirectX 8 to 11 | DXVK, or else Wine's own on top of OpenGL | the same, but running directly on the ARM processor |
| DirectX 12 | not possible, as on a PC | VKD3D-Proton, directly on the ARM processor |
| DirectDraw, DirectX 1 to 7 | Wine's own on top of OpenGL | the same |
| OpenGL | Mesa's Zink | the same |
| Vulkan | Mesa's Turnip | the same |
| .NET | Wine Mono | the same |
| Video | FFmpeg | the same |

### A start that repairs itself

On a PC, the store installs what a game needs, and the player searches the web when it still fails. Here the app has to do both.

1. **Before the start**, `LibraryCheck` follows the libraries that the program cannot start without, through the ones the game brings along. For those that neither the game nor Wine has, `Redistributable` looks in the game's folder for the installers that games usually ship: Visual C++, PhysX, OpenAL and DirectX. They run once, quietly.
2. **After an early end**, `LogReader` names the reason: missing libraries, a function Wine lacks, no way to draw, or a crash. Helper programs that watch the game do not count.
3. **`Recovery`** has one answer for each reason: run the installer, use the other DirectX layer, or after a crash start once more in the same way, then without the new ways of the graphics driver, then with the ready-made driver, then translate more carefully, and for 64-bit games then with the older version of FEX. When the log says that the graphics chip stopped (`ChipStops`), the driver is changed at once, also when the game only stands still. None is used without its reason, and none twice, so it always comes to an end.
4. **What helped is kept** for that game once it has shown pictures for 20 seconds. After an update of the app it starts again with the usual way, because the reason may be gone.
5. **If nothing helped**, the end page gives the reason in plain words, with the last message of the game itself.

A game that the player stops, or that ran for 20 seconds, is never started again by itself. Up to then the app also starts one again that has not failed, if it turns out to need another way to reach its buffers, see "DirectX 12 games that nobody has tried".

### DirectX 12 games that nobody has tried

Three things stood between the app and a good first start of a large DirectX 12 game. 0.9.4 works on them without the name of any game.

**Buffers larger than the chip reaches.** DirectX 12 lets a program see up to 2 GB through one view of a buffer. Most Adreno 7xx chips reach 128 MB of a raw or structured one, and 128 million elements of a typed one. What lies behind that reads as zero: objects are missing or have wrong textures. Turnip has slower ways that reach everything, but uses them only for a handful of games that its makers know by the names of their programs. Now our DirectX 12 layer says it when a game makes such a view (`playcrest_check_buffer_view` in `engine/native/vkd3d.patch`), and the app turns on the way for that kind of buffer (`LargeBuffers`). Games make their large views while they start. So if no more than 20 seconds of pictures were shown, the app starts the game again by itself, and remembers it for good, at once. Later it only remembers. All other games keep the fast way and pay nothing. Only the Adreno 700 series is treated like this: Turnip has no such way for older chips, and newer ones reach everything.

Checked on a PC with the limits of an Adreno 750 put in: views of exactly the limit say nothing, larger ones are told once for each kind, and a view that only claims more than its buffer has says nothing. Neither does one of 2 GB on a chip that calls its limit one byte less. Not known: how much slower the other ways are on the phone, and whether a game makes such a view without ever reading behind the limit. It would then be slower for nothing.

**Memory.** A game that Android closed for memory gets smaller textures at its next start, but only our layer for DirectX 10 and 11 can do that. With DirectX 12 a game is told of five sixths of the usual graphics memory (on a phone with 12 GB 2.5 instead of 3 GB), and after a second time of two thirds.

**What a game is told, and what it takes.** Miles Morales was the first DirectX 12 game to show pictures (0.9.6, 2026-12-30), but only its loading screen, for 266 s. It was told of 3 GB, took about 4.4, and Android closed it. Its graphics memory still grew at the end, so it may have been loading all the time, slowed down by a phone that fetched back memory 2,500 to 7,700 times per second. Or it was stuck and only took more and more. The log of that start will tell. The speed of a loading screen says nothing about the game's. A game counts its textures and render targets, but on a phone everything that waits to be uploaded is in the same memory. A PC keeps that apart. Since 0.9.7 our DXGI looks at what is really taken (`limitBudget` in `dxvk.patch`): while that is more than the phone's share, it tells the game of less, step by step once per second, and of more again when there is room. A DirectX 12 game starts with three quarters. A small game that believes what it is told ends at 928 MB with a limit of 1024 and 416 MB on top (`native.py test budget`), instead of 1440. That only helps games that ask again while they run, and whether this one does is not known. The report now says so ("told memory"), and for DirectX 12 also what the memory is taken for, with the part that the game itself has declared asleep. Here that part still stays in memory.

**Memory that is asked for and never used.** With 0.9.7 the same game was told of less, and Android still closed it, about a minute after its start. A read-only look at its memory while the owner opened it (`visit.py --live`, 2026-12-30) showed why: the game had asked for about 1,100 MB for things on their way to the chip, one piece of it 800 MB long, and had touched about 130 MB of that. It also has two lists of textures with a million entries, 183 MB each, which our DirectX 12 layer filled with empty entries from one end to the other. On a PC with Windows, a program that asks for much and uses little costs little. The phone's graphics memory is all given at once, so here it cost about 1 GB.

Since 0.9.8 our driver gives such memory in pieces of 1 MB when they are first touched (`engine/later.h`, and `LATER` in `engine/turnip.py`). The driver reserves the addresses for the processor and for the chip, and a touch of an empty piece stops the thread for a moment: the piece is made, tied to the chip's address first and then to the processor's. What the chip reads from a piece that was never written is zero, as before. When Windows reads a file straight into such memory, Linux would not stop but say that there is no such address, or read only half. So the calls for files and sockets in Wine's core go through ours, which touches the pieces first. Our DirectX 12 layer asks for this kind of memory for heaps and buffers that a game only writes to, and for the lists of textures that shaders see, and it no longer fills a new list when an empty entry is all zeros. Lists that only the processor sees, and the notes beside each list, come straight from Windows and cost nothing until they are used, with every driver.

Tested without a phone's chip: eight threads that write while signals arrive all the time, files, sockets, no memory left, and 12,000 buffers that come and go, on the Android emulator with a pretended chip (`later_test.c`); and the right pictures and numbers with our layer on a PC (`native.py test later`). The app tests the part that talks to a real Adreno itself after an update, before the first game (`gfxtest64.exe later`): eight threads fill two thirds of 256 MB, the chip reads all of it, and the memory must really have been saved. If anything is wrong, games get all memory at once, as before, and the report says why. If a game crashes, its next start is without it. For this game about 1.1 to 1.3 GB of 3.6 less is a calculation from the look at its memory, not a measurement, and it does not show that the game then gets through its loading screen. The report has a new line for it, "later memory".

On the Galaxy S24 Ultra (0.9.8, 2026-12-30) this part worked: all 1,425,408 marks were right, files arrived whole, and the driver gave nothing for the empty buffer and all 256 MB for the full one. But the app refused it, because the test counted double: a phone has one memory, DXGI names it as the card's and as the rest, and the test added both. The PC has two, so it never showed there. The owner's next start of the game was therefore without the change, and Android closed it again after 130 s, with 3.8 GB taken, 1,080 of it for uploads. The game read about 30 MB per second from its files until the end, which was first taken for loading. That is not known: this number counts what programs ask for, and our own copies to the file of sleeping memory are in it. 0.9.9 counts once, `native.py test later` now also runs with one memory for all, and the test goes on after a fault, so that one visit tells all of them. With 0.9.9 the same phone passed all of it: 0, 170 and 256 MB for an empty, a two thirds used and a full buffer, 1 MB instead of 183 for a new list of a million, untouched entries read as nothing, and everything came free again. The first touch of a piece takes about 1 ms there, at most 1.3 in 20 tries. A game that touches many new pieces during one picture will show that as a short halt; whether one does is for the next report.

**What 0.9.9 showed, and a first explanation that was wrong.** When this was written, our own file of sleeping memory looked like the cause. The look at 0.9.10 below found another one. Three minutes in the same game, until the owner ended it: 42 pictures per second in the first, then 17, 4 and 2, with the graphics chip busy for a quarter of the time and the processor for a fifth. So the game waited. Memory was not short any more: 0.9 GB had become 1.6. But the game stood still 7,500 to 8,400 times per second until a piece of memory was fetched back. In the same two minutes compressed storage lost some 2.3 GB of contents, because `engine/aside.h` moved them into its file. It takes memory for unused that was packed for 15 to 30 seconds. This game came back for it later, and from the storage a page takes many times as long as from compressed memory, with the file being written at the same time. A single round lasted more than a minute and moved all of that before the thread looked again. In God of War, which hardly touches such memory again, the same code had helped.

Since 0.9.10 it finds out whether it helps. Every 3 seconds it looks which moved pages came back. What was needed twice becomes ordinary memory again and must stay packed for three minutes before it is moved another time. A round moves 64 MB at first, and twice as much only when the last one did no harm. When more than a quarter of what was moved lately comes back, everything has to stay packed longer first, up to four minutes. On a small virtual machine with Android's own kernel, 1.5 GB of memory and a slow disk, a program that goes through 1.1 GB every 12 seconds, more than fits, made 21.4 of 30 pictures with the old way, 12 to 14 at its worst, and 29.3 with the new one. With a program that leaves 1 GB alone both made all pictures; the new way had moved 320 MB after half a minute, the old one 561. `aside_test.c` has a new part for memory that is needed again. None of this was measured on a phone yet, and it does not show how fast the game itself is.

The report of 0.9.9 also said that 684 MB were given later, without the piece of 800 MB that had started all this. Our layer had only looked for the usual name of upload memory. A game can also describe it by its properties ("custom"), and Windows treats both the same. Whether this game does that is not known, but such memory comes later as well since 0.9.10. The chip may write into it too, for example a counter. An empty piece would swallow that, so our layer touches the pieces first (`native.py test later`, "what the chip writes to"). The report now says when the driver refused a piece, and how many MB per second really came from the storage (`stored`).

One risk is left: a system call other than those for files and sockets that gets an address in an untouched piece fails, where it worked before.

**What really made the pictures stop: Android closing and starting programs in a storm.** On 2026-12-30 the owner played Miles Morales three times with 0.9.10 while a read-only script wrote down all threads, all cores and what Android closed. The logos ran at 57 to 63 pictures per second with the chip 85 to 91% busy. Then came the next part of loading, and within 20 seconds 39, 14 to 18, and 1 picture per second, until Android closed the app. Our file had moved only 128 to 386 MB in that minute, and 0 to 3 MB of it had come back, so it was not the cause.

When memory is short and nothing unimportant is left, Android closes services that it starts again some ten seconds later. In two minutes there were 183 starts and about 194 closings, most of them in the last 20 seconds. Starting programs and searching for memory then took all eight cores: 406 to 479% of one core inside Linux and 223 to 311% in programs, of which the game got 108 to 139%, while its threads together waited 278 to 755% for a free core. The processor's highest speed fell from 3.4 to 2.1 GHz meanwhile. So the chip was idle because the game could not prepare work for it. The cure is to need less memory, some 0.6 to 1 GB by the numbers of that minute: 3.6 GB for the chip, 2.2 GB of the phone's memory full of compressed contents.

**0.9.11 works on that amount.** What it brought in this game is below.

- *Heaps that only the chip uses.* A DirectX 12 game takes large pieces of graphics memory and places its textures and buffers in them itself; this game had 1.9 GB of them. Now they are empty at first as well. The program never touches this memory, so our DirectX 12 layer announces a part when something is placed there or tiles are mapped to it (`playcrest_give_part`), with a call that has no other effect in this place, and the driver gives all missing pieces of the part at once (`tu_later_open`). Tiles need real memory and not a place, so the driver looks up the pieces for them. A part that was given stays until the heap goes, because a game may expect old contents there. How much this saves depends on how full a game keeps its heaps, which nothing has told so far. `native.py test later` places a picture, a buffer and tiles in a heap of 256 MB: 12 MB are announced, all before they are used, and all contents arrive. The app repeats that on the phone's own chip before the first game.
- *What lies there.* The report has a new line, "placed memory": textures by their longer side, what is drawn to, buffers, and tiles, in MB and number. It decides whether smaller textures would help a DirectX 12 game.
- *A smaller PC.* A game that Android has closed for memory more than once (`LEAST_MEMORY`) is told of 8 GB of memory, the least that large games ask for, and of half of that for the graphics card to share (`PLAYCREST_PC_MEMORY` in `engine/quickwait.py`, `dxgi.maxSharedMemory`). All others see the phone as it is.
- *Sleeping memory goes faster.* The first round moves up to 256 MB instead of 64, and only much that comes back makes the rounds small.
- *Memory that is always needed and was counted once.* `aside_test needed` did not always pass, also with 0.9.10: up to 52 of 96 MB that a program used all the time stayed in the file. A page that Android threw out and fetched back between two looks was there at both, so it never counted as having come back again. What three looks in a row find in memory is now taken back as well. The test then passed four times out of four, and a version that brings nothing back still fails it.
- *Two new numbers.* `waits` says how long the game's threads waited for a core, in percent of one core, and `cores` how fast Android lets the fastest core run. The storm would have been visible with them.

**What 0.9.11 brought: not enough.** The owner started the game twice the same evening while everything was watched, reading only. Again 57 to 61 pictures per second in the logos, then the storm. The first start was closed by Android after 111 s, as before. The second got as far as the loading spinner and was still open after 227 s, with 4 to 12 pictures per second, 761 starts and 786 closings of Android's programs in three minutes, and the game's threads waiting 500 to 1,750% for a core.

- The graphics memory at the moment the storm began was the same as with 0.9.10, 3.65 GB on the whole phone against 3.6. The heaps are nearly full: this game keeps some 750 MB of textures (374 MB of them 1,024 wide, 684 pieces), 868 MB of things to draw to, and 971 MB of buffers there. So leaving empty parts out saves next to nothing here.
- Being told of a smaller PC changed nothing either: still 1,080 MB for uploads.
- Moving sleeping memory works as meant now: 1,595 MB moved in the second start, 124 came back, and the game's own memory went from 3.0 to 2.0 GB. The storm went on all the same. Android closes programs when free memory and file memory not in use are low together, whatever `MemAvailable` says; those were 0.3 to 0.8 GB.

549 MB of the buffers are only 14 pieces that the game makes before it loads anything. Whether it fills them is not known. A buffer that the chip's programs cannot write to is only filled by copies, and our layer sees every copy, so its memory could come then. Smaller textures are the other large amount, as in DirectX 11, at the price of some sharpness.

**0.9.12 gives a game a ceiling instead of hoping.** The versions before took memory away where it was not used. This game uses nearly all of it, so something has to become smaller, and before Android begins to close programs. Two games show where the limit of this phone lies: God of War was played for ten minutes with 3.0 GB for the chip and 1.9 GB of its own, and Miles Morales ended with 3.65 and 2.0.

- *Textures without their largest size.* On a PC a DirectX 12 game places its textures itself, in memory whose size it has worked out, so a layer cannot simply make smaller ones. Now our driver can leave the largest levels of a texture without memory (`playcrest_leave_out` in `engine/turnip.py`). All levels keep their numbers, so what the game copies and asks for stays right: copies into missing levels are dropped, and views begin at the first level that is there. Only plain compressed textures from 256 pixels on are touched, never anything a game draws to. The first level is three quarters of a texture.
- *The ceiling.* `PlayOptions.graphicsCeiling` is what the phone has for Linux less 8,600 MB for Android and the game's own part: 2,484 MB on the test phone, none on phones with 16 GB. From two thirds of it on, new textures go without their largest level, and none is larger than 1,024, or 512 above the ceiling (`playcrest_levels_less`). A game that Android has closed starts with five sixths and then two thirds of it. A light game never reaches it and keeps everything.
- *Games that make textures larger by copying.* Some copy all levels of a texture into a larger one. If each step lost a level, the picture would get softer and softer. The layer counts such copies, and once there is one it only keeps to the limit for the size.
- *Buffers that come with their contents.* What the chip's programs cannot write to is filled by copies only, and our layer sees each of them. So its memory is given when the first copy into a part arrives. Small heaps get none until something is placed there.
- *Sleeping memory hurries when it matters.* Below a quarter of the phone's memory it goes on as before. Below an eighth it now looks every 6 seconds instead of 15 and moves four times as fast. In a small Linux machine with too little memory it had 220 to 450 MB in the file after 30 seconds, where 0.9.11 had 144. The price was 27 to 29 instead of 30 pictures per second in the first ten seconds.

By calculation, smaller textures save about 520 MB in this game, or 280 if it copies textures into larger ones. What the buffers save is not known. At least 1.3 GB less than 5.6 is needed. **None of this has run in the game yet**, and only the phone's own chip can say whether the levels without memory work there. `native.py test fewer` compares some 4,500 levels of 480 textures with and without a limit and a ceiling on the PC, where every level is right, but the PC's driver gives them all their memory. So the app repeats the test on the phone before the first game, and keeps whole textures if it fails.

**What the phone said to 0.9.12.** Every one of 332 looks at levels was right on its own chip, so textures without their largest levels work there. The app turned them off all the same, because the test wanted less memory than it found. That was a fault of the test: the layer takes memory for textures in pieces of 16 MB, and the few reduced ones, 8.1 MB, filled half of one. That piece and 10.7 MB of plain colors, which are never reduced, are the 26.7 MB the phone measured, where whole ones would have needed about 58. Since 0.9.13 the test makes 64 textures more and judges by those: 88 MB whole, 24 MB reduced, and at most 52.8 taken. On the PC, whose driver saves nothing, they take 88 to 96. The other new part passed: a buffer of 256 MB takes 0 MB empty and 4 with 3 MB in it.

**What the game said to 0.9.13.** Nothing got better. The phone had accepted every part, but the graphics memory came to 3.65 GB as with 0.9.11, the loading screen ran at 1 to 7 pictures per second, and Android ended the game after 149 s. The recording shows two parts that never took effect. None of the 681 textures of 1024 lost a level, probably because of a flag that lets two queues use a texture at once, which our rule took for a reason to leave it alone. And 14 large buffers, 550 MB before anything is loaded, still took all their memory at once, because programs of the chip may write to them. A test of our own that passes says that a part works, not that a game uses it.

**0.9.14, not played yet.** Such textures are included. A buffer that the chip's programs may write to gets memory where a view for writing is made, or from an address that a command names; if the chip itself finds the address, all of them get everything. In the test, a buffer of 256 MB with a view of 3 MB is given 4. The report now lists the largest groups of textures and buffers with their flags and how many were used, so one start tells what fills the memory. At most this saves some 800 MB by calculation, and the game needs about 1.3 GB less.

**The first start and the second.** With 0.9.14 (2026-12-31) Miles Morales reached its world for the first time, on the second try; the first ended while loading. The owner sent the report of the second start only. But 14 earlier starts with recordings show the same pattern. A start after a pause found 2,300 to 2,900 MB free after ten seconds and 9 to 11.5 GB of 16 left for packing. A start right after another one found 3,500 to 4,100 MB and 13 to 14 GB, because the first had made Android pack and close the other apps. The second start of 0.9.11 also went on for 255 s where the first ended after 111. Nothing else that was looked at differs: prepared shaders are kept over updates, and what was learned was the same. The savings of 0.9.14 were not the reason. The report shows that they came to almost nothing: 877 of 892 MB of the large buffers had memory after all, since the game makes views of them as a whole, and most of the 1024 textures have a single level, so none can be left out.

So since 0.9.15 the app makes that room itself (`RoomService.kt`). Before a heavy game starts, a process of its own asks for memory in pieces of 32 MB until 45% of the phone's memory would be free, or until nothing more comes, for 12 seconds at most, and gives everything back. Android counts it as less important than the app, so if this is too much, it ends that process and not the app. On an emulator with 4 GB that other programs had filled, 911 MB became 1,430; Android did end the process there, and the app went on. How much a real phone gives, and whether a first start then goes as well as a second, is not known yet. The report says it ("made room"), and now also has a short form of the start before, so that two starts can be compared.

**What the world of that game costs.** In play it showed 11 pictures per second, with the graphics chip 90% busy at 650 MHz and the heat at 93% of the limit. The phone's memory was still full (4.2 GB for graphics), but the chip was the limit. What it spends its time with is not known. "Measure the graphics chip" in the settings now sums up Turnip's times for every pass and puts them into the report, without a cable. Two more questions go with it: how the game uses its 1,080 MB for uploads, of which about 930 have memory, and how much of its large buffers is ever filled ("upload memory"). If it goes through the upload memory in a circle, most of it could be given back.

**Every automatic choice can also be made by hand.** The settings have a page for memory now: the largest texture, video memory, graphics memory at once or when it is used, the PC's memory, and moving unused memory. New elsewhere: the graphics driver, DXVK or Wine's own layer, the number of threads for shaders, the version of Windows, the translator for 64-bit programs, and the number of cores, the fastest first. All stay automatic until the player changes them, and what the player chose is never overruled by what the app has learned.

**A loading screen is not play.** The report of that start looked like four minutes of play at 26 pictures per second, and was first read that way. Since 0.9.7 the report counts how often the player pressed something and how many MB per second the game reads from its files. No presses means that perhaps nobody played yet, and a loading screen that reads nothing for minutes is stuck.

**A slow moment is not a broken driver.** The same report showed that the app had given up all new ways of its driver after this update: its drawing test had not reached ten pictures in two seconds. The test now waits up to 25 seconds for them, because it is about right pictures and not about speed.

**A game that waits for an answer nobody sees.** The first start of Marvel's Spider-Man: Miles Morales (0.9.4, three times, never a picture) stood still in a message box: "No installed graphics card has been detected on this PC". The box did not reach the phone. The file of the socket to the app's screen was gone from the app's cache folder, and the app made it only once in its life. Who took it is not known: storage was not low, so a cleaning tool or "clear cache" is as likely as Android itself. Every game would have stayed black until the app was closed. Now it lies in the app's files, each start checks that it is still ours and otherwise makes a new one (`screen_door.h`, tested on ARM Android with `engine/native/door_test.cpp`), windows try again until they are seen, and the starting page and the report show the text of a message box. Wine's own server folder is still in the cache, but Wine makes it anew at each start.

Why the game finds no card is open. It had already made two DirectX 12 devices, and it said the same with the chip's real name and with an NVIDIA one. One wrong thing was ours: a trial version of `nvapi64.dll` from December 29 was still in Windows on this phone and knew no cards. Updates now take out what the app no longer ships (`AddedFiles`). In the log, the game was given a screen by DXGI only once, two seconds before the message, and nothing after that shows it asking DXGI for one again. That may point to what Windows itself says about screens and cards. For the next start our layers write down what the game is told about cards, screens, sizes and devices ("Playcrest asked").

The app also has a general answer now to a program that writes about the card or the screen in a window and then ends (`Problem.Refused`). It starts it again with a screen of at least 720 rows, because a heavy game gets 600 here and hardly any PC has so few, and if that does not help, with the usual screen and the name of an AMD card. It only believes a window that came before the first picture, and a crash comes first. These starts also have Wine's own notes about screens and cards in the log, until the game draws. What helped is remembered. This game did not need either: the window is only a warning, and once the player could see and answer it (0.9.6), the game went on to its loading screen. Why it gives the warning is still not known. People with an Intel card under Linux [have seen the same one](https://universal-blue.discourse.group/t/no-graphics-card-detected/9713). The log showed another fault of ours: a small program beside the game had crashed long before, and the app would have taken that for the reason and started the game again for nothing.

**What the log says when Android closes the game.** Until 0.9.3 the log was only in memory and gone with the app, in exactly the sessions that matter most. Now every line is in a file at once (`KeptLog`): the start and the end of the last two sessions, never more than 384 KB for each. When the app itself starts a game again, that is still the same session. `tools/visit.py` fetches them. The report that a player can send has the complaints of the graphics layers and of Windows, each once and without names of files, what happened before the first picture, why the app started the game again if it did, how long no picture came during play, and how the game ended. A report now also exists for a game that never showed a picture.

### Games that come as a setup program

A setup program runs like a game, in its own windows, and the player answers it. The Windows screen has only 540 rows then, so that its small text and buttons are large enough for a finger.

What it installed is found by comparing drive C before and after (`library/Installed.kt`), which works for every kind of setup program: new programs and new shortcuts, outside the folders that Windows and setup programs use themselves. A shortcut gives the game its name and says which program starts it. A game installed there keeps its place on drive C, because the registry names that place. Removing it deletes its folder but does not run its uninstaller, so entries in the registry stay.

### Typing

A character that an American keyboard has is typed with its key, because games look at keys. Any other goes to Windows as a letter without a key (`KEYEVENTF_UNICODE`). Android's keyboards correct and replace what they typed before, and `play/Typing.kt` turns that into backspaces and new letters.

### Controllers

Games ask for a controller in four ways: XInput, DirectInput, the older `joyGetPosEx`, and raw input. All of them get the same Xbox 360 controller, from one shared memory (`pads.h`) that holds four.

- **XInput** is a library of our own that reads the memory. It needs no driver, so it works even when Wine's devices do not.
- **The other three** come from Wine's own driver. The part that Wine leaves to SDL (`winebus.so`) is replaced by `engine/winebus/pads.c`, which reads the same memory and sleeps until something changes.

Some games ask in two ways and would then see two controllers. Real Windows has the same trap, and games know it by the letters `IG_` in the device's name.

Real controllers differ in what they call their parts. `play/RealPad.kt` turns all of them into an Xbox controller: by name where Android knows the name, otherwise by what most controllers have in common. For games that know no controller at all, `play/PadKeys.kt` turns the same parts into keys and mouse. So a player with a controller can play every kind of game.

### Speed for heavy games

Three things hold a heavy game back on a phone, and each has an answer for all games:

1. **The processor.** A 64-bit game can spend most of its time in DirectX. `engine/native.py` builds DXVK and VKD3D-Proton as ARM64X files, which a translated program can call, but which are not translated themselves. For 32-bit programs Windows has no such mix. DXVK also prepares every shader that a game has. Two threads do that instead of five, so that the phone stays cooler, and all five work only on shaders that are needed at once.
2. **Memory.** A phone's graphics chip shares all memory with the game and Android. When too much is in use, Android moves it to compressed storage and back all the time. So games since DirectX 10 are told of as much graphics memory as the phone can spare (`PlayOptions.videoMemoryOn`), not of all of it. Prepared shaders that nothing is drawn with are freed on phones with less than about 14 GB, and come back from storage. DXVK's own code for them stays in its file and is read when a pipeline needs it, and shaders that the driver has from an earlier start are not prepared again (`engine/native/dxvk.patch`). Graphics memory is taken in pieces of at most 8 MB, because Android cannot move out what a piece leaves unused; the end of this point tells how that size was chosen. DXVK hands it out in pages of 8 KB instead of 64, because every texture is rounded up to whole pages and a large game has thousands of small ones. In the same scene of God of War, DXVK then took 2923 MB instead of 3329. It also gathers scattered free space much earlier than on a PC, and tells games of a budget that leaves 768 MB for the rest of the phone. The last two have not been measured in play, and God of War does not ask for its budget. What the graphics driver prepared is kept outside the cache, which Android empties when storage runs short (`preparedShaders`). So is what FEX translated: a folder for each game, up to 1 GB for one and 3 GB for all (`KeptCode`).
   Android also never gets back what a program frees with `free`: after preparing 75 shaders in a test, one held 34.7 MB, of which it used 16.1. So `engine/giveback.h` runs in every Windows program and returns that memory, but only while less than a quarter of the phone's memory is available, and more and more rarely when there is little to return. In a test with four busy threads it returned 211 of 229 MB, nothing in use was harmed, and no request for memory took longer than 2 ms. Not measured in a game yet. A session's record counts how often the game stood still until Android had fetched back a piece of memory (`fetched`).
   **When Android closes a game.** On a Galaxy S24 Ultra, 0.8.2 played God of War for eight minutes without the fall in speed of earlier sessions, and then Android closed it in the middle of a fight. Its log tells the order: 0.98 GB was still available ten seconds before. The game then fetched back up to 4,000 pieces of memory per second, free memory fell below Android's limit, and within 13 seconds Android closed every program behind the game, then its own keyboard, then the game. Compressed storage was not full (9 of 16 GB were free). 3.7 GB of graphics memory were the largest part that could not be moved out, and it had grown from 2.6 GB.
   So the app learns from it. If Android closed a 64-bit game up to DirectX 11 during play because memory ran out, its next start leaves out the largest sizes of textures: those above 1024 pixels for a small picture, above 2048 for a larger one, and half of that if it happens again (`Recovery.afterClosing`, `PlayOptions.textureLimit`). This is our own option in DXVK, `d3d11.maxTextureSize`. The limit is one size for all textures and not a number of sizes, so whatever a game copies between two textures is in both or in neither. It only touches compressed textures that shaders read and the game cannot map. The game is not told. `python -I engine/native.py test` fills, copies and views such textures in every way that this touches, on the graphics card of a PC, against that PC's own DirectX: the same sizes are read, and 300 textures of 2048 pixels take 240 MB instead of 816. How much a real game saves depends on its textures; what it did in God of War follows. Each session now records what its graphics memory is for ("graphics memory after ..."). A shader that names a size by number, or reads single points by their place, gets a coarser one than it asked for; the player can choose whole textures again. Games with DirectX 9 or 12 do not have this.
   **When it closed the game again.** With 0.8.3 and textures of at most 1024 pixels, God of War took 3.28 GB of graphics memory at most, not 3.74. Android closed it all the same, again after eight minutes and in a fight, after 55 seconds of struggling instead of 13. The record shows where the memory was at that time. DXVK had taken 2859 MB: 1200 for textures, 570 for what the game draws into, about 835 for buffers, and 254 that nothing was in. (An earlier version of this page said that about 400 MB more belonged to the graphics driver. That was wrong: it holds little of its own.) The game's own memory was roughly 3.5 to 5 GB, most of it in compressed storage, which itself takes about a third of that. And the 1.4 GB that Android called available were less than they seemed: Samsung's phones keep 512 MB of them for the camera (`RbinCached` in `/proc/meminfo`), and no game can get those.
   So 0.8.4 does three things. The pieces of graphics memory are at most 8 MB. `engine/native.py test` measures this with a program that keeps about 450 to 600 MB of textures and buffers and exchanges some all the time: with pieces of 64 MB, 245 MB were taken in vain on average, with 8 MB 111. Small pieces alone would have been a mistake: buffers that a game writes anew for every picture then got new memory every time, which took 2.5 ms for a picture instead of 0.05. They now get a piece of just their size, which waits for the next picture. Second, a heavy game starts without the largest textures on a phone with less than about 14 GB, instead of being closed once first. Third, the record of a session names the largest kinds of textures, buffers and pictures, the textures that nothing was drawn with for half a minute, the game's own memory, and what the phone keeps for itself.
   **What 0.8.4 showed.** Played for five and a half minutes: 24 pictures per second on average, then Android closed the game again. DXVK had taken 2749 MB, 110 less than before, but the game's own 4.05 GB were almost all in compressed storage, which took 2.8 to 3.2 GB of real memory for them. In the last seconds the game fetched back up to 18,360 pieces of memory per second. Three numbers of its record pointed at what to do next, and 0.8.5 answers two of them:
   - *Compressed storage is still memory.* `engine/aside.h` runs in every Windows program. While less than a quarter of the phone's memory is available, it looks every 15 seconds for memory that has been in compressed storage for two rounds, and moves it into a file, which needs no memory at all. (Since 0.9.10 only as much and as early as does no harm, see "What 0.9.9 showed".) The game notices nothing: a page that it touches comes back from the file. Before a piece is exchanged, the copy is compared with the original while nothing can write to it. The file has no name, so it goes when the program ends, at most 8 GB are written in one session, and 3 GB of storage always stay free.
   - *15,922 textures of 64 pixels and less took 430 MB*, 27 KB each for some 5 KB of contents. An Adreno keeps textures in tiles, and for that Turnip starts every row of blocks at a multiple of 1024 bytes and rounds the height up to 16 rows. `engine/turnip.py` builds a Turnip that keeps small textures without tiles, in short rows. Asked in the small ARM machine described below, a BC7 texture of 64 pixels with all its sizes takes 5.7 KB instead of 36, a BC1 one 3.1 instead of 20. That should save some 300 MB in this game.
   - *774 MB of textures were not drawn with for half a minute.* Next.

   **What 0.8.5 showed.** Eleven and a half minutes of God of War, until the player ended it: the first session of that length since the picture got larger that Android did not close. The game's own memory in RAM and compressed storage fell from 4.05 to 1.9 GB, with 2.2 GB in the file, and hardly any of it was needed again: mostly below 200 pieces per second after the third minute, 18,360 at worst before. The driver was not used. Built without a window system, it did not say that it can show pictures, and DXVK refused it; the app then took the ready-made one by itself, as planned. 0.8.6 corrects that. A program in the small ARM machine now prints all that both drivers say about themselves, some 850 lines: they only differ in names for desktop window systems, which `windows_vulkan.cpp` hides from games anyway. The test also measures how long the chip needs to read small textures without tiles, and the session's report says it.
   The speed was 23 pictures per second, with 91% of the seconds below 28. That was the clock: a picture took 29 million turns of the graphics chip, as in the sessions before, but from the second minute on the chip ran at 629 MHz, not at 680 to 900. At that cost, 30 pictures need about 880 MHz.

   Both have to prove themselves on every phone, by programs that the app runs after an update, before the first game starts. For memory, four threads use 96 MB in all ways that Windows has, while all of it is moved all the time (`wintest.c`, `memory`). For the driver, 960 textures in 16 formats and 9 sizes, filled in the ways games do it, are compared with the same ones kept the usual way, and read back byte by byte (`gfxtest64/textures.cpp`); then it has to draw with DirectX 11 and 12. If the shortest rows fail, longer ones are tried. If those fail too, games get the ready-made driver, or keep their memory. The driver's test then runs once more before the next game, because a hot or busy phone may have failed it, and every report says what failed. After a second crash in a row, the next start leaves out the new ways that the test had chosen (`AutoSetting.KNOWN_WAYS`), and only after a third one it uses the ready-made driver (`AutoSetting.OTHER_DRIVER`), which needs some 250 MB more in God of War. The player can choose that one too.
   Before that, the part that moves memory was tested on the computer: in an Android emulator with 16 KB pages, and with Android's own ARM kernel and the app's Wine in a machine of QEMU's that starts in seconds. There, 191 MB in compressed storage became 0. Three versions with one safeguard taken out on purpose all failed the test, as they should.
   Games write vertices and values straight into the graphics chip's memory. By default the processor does not cache that memory, and a translated program, which keeps every write in order, would wait for each one. A switch of Turnip made for emulators (`tu_override_uncached_as_cache_coherent`) gives them cached memory instead. **Measure** shows the difference as `writes_mb` and `writes12_mb`.
3. **The graphics chip.** The picture has 900, 720 or 600 rows, and `sharp_scaler.cpp` draws the smaller ones larger. A modern game with more than 20 GB of files starts two sizes down, and any game on a chip slower than an Adreno 740 one size (`AutoSetting.of`). After 90 seconds of play, a busy chip with too few pictures moves the next start one or two sizes down, and one with time left moves it back up (`Recovery.pictureAfter`). It shows on the game's page, and choosing a resolution undoes it.
   Three things are not asked of the chip any more. Turnip draws for DXVK without tiles, so DXVK no longer holds work back to suit them (`dxvk.tilerMode`). A clear distance is forced only in games up to DirectX 9; newer ones have their own setting, and forcing it also reached their shadows and effects. And small pictures are drawn larger to 1080 rows or 1.5 times, whichever is more; the display stretches the rest.

**The goal is 30 real pictures per second, all the time, in every game.** An average hides the moments that players notice, so the app counts the seconds in which a busy graphics chip stayed below 30. The next section describes what it does about them while the game runs. `speed_limit.h` holds games that use OpenGL or Vulkan themselves. What none of this can help are games that the processor or the memory holds back.

**Pictures in between.** `between.cpp` finds out how everything moved between the last two pictures of a game, and draws the one halfway. It works on finished pictures, so it needs nothing from the game or its DirectX version. What stands still, like text and maps, is recognized and kept. `pace.h` starts it from 16 pictures per second up to half of what the screen can show, and gives every picture its time. The game itself does not get faster by it, and its pictures come about half a picture later. So the app never counts these pictures as speed: the number bar shows both numbers, and what the app learns from play uses the real one. With a drawn street on a PC, they were 5 to 13 dB closer to the true picture than showing the last one again; very fast turns still leave marks at the sides of the screen.

**Lighter shading.** `lighter_shading.h` sits in our own Vulkan library, so it reaches every game. Things that write their depth get one color for two or four pixels, while their edges keep every pixel. It can be switched from one picture to the next without a new pipeline. The player can ask for it, and the conductor below may use it. In God of War's first menu on a Galaxy S24 Ultra it saved only 1 to 4%, for the reason in the next paragraph.

**What a heavy picture consists of.** Turnip can write down how long each part of a picture takes (`MESA_GPU_TRACES=print_csv` in the app's `settings.txt`). In God of War's first menu, at 600 rows and with the game's own scaling, the scene itself has only 356x200 pixels. The rest of the work does not depend on the size of the picture: more than half is calculation, two fifths of that in 384 small steps (by their shape, probably fog in the air), and most of the other half goes into the shapes of 720 objects and their shadows. So in this menu fewer or coarser pixels cannot help, and the game's own settings for fog and shadows can. In play, with the game's own scaling off, the same 600 rows are drawn in full, four times as many pixels. Then one picture of a still scene took 40 ms: about 41% of it for shapes (16% for the scene itself, 15% for its shadows) and about 55% for calculation, a quarter of which is the same small steps. In a session with a warming phone, the player's average went from 29.6 to 22.7 after switching the scaling off, partly because of the heat.

**What made it stutter.** On a Galaxy S24 Ultra, two sessions fell from 30 pictures per second to 6 within a few minutes. Two causes were measured. The phone's skin reached 45 degrees, and Android lowered the graphics chip from 903 to 366 MHz. And game, graphics memory and the rest of the phone needed more than the 11 GB there are, so Android moved up to 15,000 pages per second back from compressed storage, while both processor and graphics chip had little to do. Part of both was waste in DXVK: at every start it loaded 25,000 prepared shaders only to free them. One minute after Play, the changes above took the page faults from 144,000 to 4,000 per second, the processor from 4.2 to 2.7 cores, and the game's own memory from 3.4 to 2.7 GB. In play, the first three minutes went from 19 to 23 pictures per second to 30, and 15 minutes averaged 27. What is left is heat: after ten minutes the graphics chip was fully busy at 629 MHz, which is enough for about 25 pictures of this game.

Heat ties them together: Android slows the graphics chip down when the phone's skin passes about 42 degrees, whichever part made it warm. Work saved on the processor is speed for the graphics chip a few minutes later.

The options of the DirectX layers go through a file, `C:\windows\playcrest-dxvk.conf`. DXVK ignores an environment variable of 260 characters or more without a word, so up to 0.7.0 nothing in the settings reached a game for which a graphics card was chosen. A log shows what arrived under `Effective configuration`.

## The conductor

Settings are usually chosen before a game starts, by the player or from a list of games. Playcrest also changes a game while it runs, and finds out on the spot whether that helped. `Conductor` decides four times in a second, and `live.h` carries its orders into the game's process.

1. **Watch.** When the graphics chip is busy and stays below 28 pictures in a quarter of the last 10 to 20 seconds, the game is too heavy for this phone in this place.
2. **Hold at 30.** This costs no detail. The chip rests in light scenes and is cooler in heavy ones.
3. **Try, do not assume.** How much lighter shading saves differs between games and chips, and it can save nothing. A `Trial` switches between the two every 1.5 seconds, in the order old, new, new, old, so that a slow change of the scene or the heat falls on both alike. It ends as soon as the rounds agree, usually after half a minute, and keeps the coarser picture only for a gain of at least 4%.
4. **Let go.** With time left for 45 seconds it takes the last step back. If that was too early, it waits twice as long the next time.
5. **Remember.** The next start of the game begins where this one ended, also with what did not help. Only a game that could not be kept at 30 gets a smaller picture then.

What is known about it so far comes from a computer, not from a phone:

| Question | How it was checked | Result |
|---|---|---|
| Does the switch reach the picture? | DirectX 11 and 12 test programs on a PC, one set of pipelines, six changes, pixels compared | Right after every change |
| Does it notice a real gain in the noise of play? | Recorded seconds of GTA IV and God of War, with a made-up gain | A gain of 8% was found in more than 9 of 10 cases, no gain was taken for one in 7% or fewer |
| Does it help in the first session? | A simulated phone that heats up like the recorded one, ten minutes, a game that is below 28 in 43% of the seconds | 41% if lighter shading saves nothing, 21% if it saves 6 and 10%, 4% if it saves 12 and 20% |
| Does it leave others alone, and come to rest? | The same phone with light games, games held back by the processor, and one hour of a very uneven game | No change to the first two, at most 3 changes in the hour |

So holding alone helps little. The conductor is worth as much as the steps it can try, and it is made to take more of them. Whether lighter shading is a good one is the first thing to find out on the phone.

## What decides speed, and what follows from it

A recording of GTA IV on a Galaxy S24 Ultra shows it. The graphics chip ran at 822 to 847 MHz for the first two minutes, and at 629 MHz from the fourth minute on, busy all the time. The processor had more than half of its time left. **In a long session heat decides, not the fastest moment.** So the number to improve is the energy for one picture. Work that is saved anywhere, also on the processor, comes back as speed.

That is why `SessionRecorder` writes down every second of play on the phone: pictures, load, clock, heat, and, without a cable, the power from the battery. The numbers never leave the phone.

### Where the power goes

Measured on a Galaxy S24 Ultra with God of War, from the battery's current. The uncertainty is about 0.6 watts.

| | |
|---|---|
| The game running, compared with the same picture standing still | 5.5 to 10.4 watts, usually 8.3 to 9 |
| One middle core at 3 GHz, fully busy | 2.1 watts |
| The largest core, fully busy | 4.8 watts |

From these, the processor takes about 3.5 to 4 watts and the graphics chip 5 to 5.5. That split is an estimate, not a measurement.

| Tried | Result |
|---|---|
| Keep a folder's names (`quicknames.h`) | 14% less processor work for a picture. Kept |
| Draw pictures turned for the panel | 2 to 5% less work for the graphics chip. Kept |
| Lower clocks from the app | Android refuses |
| Hint sessions that ask for less power | Accepted, but neither clocks nor power changed |
| Keep the game off the largest core | No clear effect |
| Keep the game off the fast middle cores | 27 pictures became 20 |
| Other ways for the game's threads to wait for work: a longer pause, or sleeping after a while | The same or more work |
| Not keeping FEX's translated code | About 3% less work, within what differs between runs, and slower starts |

Smooth motion takes about 4% of the graphics chip's work.

### What did not make a heavy scene faster

Tried in God of War on a Galaxy S24 Ultra, in one still scene at 600 rows without the game's own scaling, each compared with the usual way within minutes:

| Tried | Result |
|---|---|
| Drawing in tiles (`gmem` in Turnip's `TU_DEBUG_FILE`, which works while a game runs) | 26 pictures became 15. Every single pass took longer, so choosing tiles for some of them cannot help either |
| A library in the place of NVIDIA's NVAPI, with which games say that a row of calculations need not wait for each other | The game loaded it, but the 383 small steps took the same 6 ms. There are only about 120 waits in a picture, so these steps did not wait before either. Taken out again |

Tried on the computer, without the phone. The first four use the phone's own graphics driver, Turnip, in a small ARM machine with an imaginary Adreno 750. It prepares calculation shaders and shows the instructions the chip would get, for 297 of them in the first row and 75 in the next two:

| Tried | Result |
|---|---|
| Looser rules for infinities and signed zeros | No fewer instructions |
| Letting the driver join multiplications and additions that a game keeps apart | No fewer instructions |
| Calculating with 16 bits wherever possible, which would also spoil pictures | 16% more instructions, because of the conversions |
| Fewer waits between steps | The driver adds none of its own. About 120 come from the game's own order, an estimated 1 ms of a picture |
| Keeping the engine's code in memory while memory is short | No clear effect in a small machine with full memory |
| Telling Android not to read ahead in the engine's files | Slower |
| Letting shaders with samplers prepare themselves ahead (later timed on the phone) | 53 more of 295 do, but steps took 1.02 of the time and draws 1.00 |
| Pages of 4 KB instead of 8 in DXVK | Left out: all rounding together was at most 31 MB in the last session |

**What 60 pictures would need.** At 600 rows without the game's own scaling, the recorded picture of a still scene took 38.7 ms, and 60 pictures a second leave 16.7. The shadows took 5.9 ms and the small steps, probably fog, another 5.9. Without either there would still be about 27 ms left, or 37 pictures a second. So no single change in the engine can bring 60 real pictures in this scene on this phone.

**Where the driver could help.** `engine/turnip.py` builds Turnip from Mesa's own source, so it can be changed. Since 0.8.5 the app has it beside the ready-made one, see "What 0.8.4 showed" above. In the small ARM machine both made the same instructions for 75 calculation shaders and followed the same of Mesa's rules for DirectX games, and ours needs only libraries that Android has. It has not drawn a picture on a phone yet. An earlier version of this page said that its early skipping of hidden parts (LRZ) was off in every pass. That was a misreading: the recordings leave that value empty unless asked for it. It works in most passes. It is off in the main one, because one of the first things drawn there may change its depth or has side effects. That pass takes 16% of a picture. But God of War first draws the same things, the same number of them, for their depth alone, so the ordinary depth test probably rejects the hidden parts anyway. Changing this rule is therefore not expected to reach the 5% that an idea needs, and it is left alone. Calculations take about half of a picture, in 77 different shaders, the largest of them 11%. Turnip runs their groups of 64 in waves of 64, where a wave of 128 would stand half empty. That was taken as given here until 0.9.0, see "Two groups at a time".

**Shaders that prepare themselves ahead (0.8.7).** The recordings show that a small thing costs almost as much as a larger one: every draw at least 1.6 to 2 millionths of a second, with 4132 of them in a picture, and most of the 384 small steps about 15. Part of that is preparation. Turnip moves whatever a shader needs only once, such as matrices from the game's constants, into a preamble. Adreno chips since the 7xx series can run it ahead, while they still finish earlier work. But that allows no ordinary registers. If the preamble needs one, it runs late, in the first wave, while all others wait.

In the small ARM machine only 92 of 295 compute shaders of God of War had an early one. For 53 of the others the only reason was a sampler. The driver has the preamble fetch the descriptors of textures and samplers, DXVK finds samplers by a number that comes with the draw, and fetching such a sampler takes a register. So the help made the whole preamble late. Now only the texture is fetched ahead in that case: 145 are early, among them all 44 of the small fog steps (15 before), none became late, and the rest of the instructions stayed the same. It concerns every DirectX 8 to 11 game with DXVK, and also vertex and pixel shaders, of which none could be checked here.

**It saved nothing.** 0.8.7 timed it on the Galaxy S24 Ultra with `gfxtest64.exe early`: 300 small steps and 1200 small draws, with a sampler and without one, for the old way and the new one. Steps took 1.02 of the old time and draws 1.00, which is no difference, and a picture of God of War cost 26 to 30 million turns of the chip, as before. The estimate had been 1 to 1.5 ms. So the preparation is not what makes small things expensive. The change does no harm and stays until the driver changes for another reason, because every change of it costs what the next part describes. The app no longer runs the comparison, and 0.9.0 took the change out again.

**What 0.8.7 showed.** The player found it slower and less steady than 0.8.5, and it was: 16 to 17 pictures instead of 21 after the fifth minute. A picture cost no more turns, but the chip ran at 470 to 485 MHz instead of 629, while the processor was 50 to 65% busy instead of 30 to 36. It was the first session with our own driver. For a new driver DXVK prepares all shaders of a game again, 25067 here, on two threads, which is the 25% that were added. With an old driver they were ready after 83 seconds. Now 18051 were after eight and a half minutes. That heat was taken from the graphics chip. Every game has such a first session, and every change of the driver brings it back. Behind those shaders also waited the optimized versions of the ones in the picture, which are faster to draw.

0.8.8 therefore changes the order (`DxvkPipelineWorkers`): shaders that something was drawn with in an earlier session come first, on all five threads, while the game still loads. A list beside DXVK's cache remembers them, and does not depend on the driver. While somebody plays, which is when there are at least 5 pictures a second with 300 draws or calculations each, optimized versions come next, and the rest gets a sixth of the time. `native.py test shaders` checks it on a PC.

**What 0.8.8 showed.** Played eight minutes later the same night: 23.3 pictures on average from the second to the seventh minute, against 22.0 with 0.8.5 and 21.5 with 0.8.7. The chip was back at 637 MHz and the processor at 38%. A picture cost 27.1 million turns, against 28.8 with 0.8.5, but the place in the game was not the same and shading was one step lighter from the start, so that is not counted as a gain of the driver.

The report also showed a fault. 19729 shaders were known to be ready, and yet they were prepared again. Mesa's store on disk is off on Android unless `MESA_SHADER_CACHE_DISABLE` is `false` (`disk_cache_enabled` in `src/util/disk_cache_os.c`). The older driver is built to store by itself, ours is not, so it forgot everything when a game ended. The same driver file in an ARM machine on a PC, with 25 of the game's shaders: after a new start 0 of 25 were there as the app had set it, and 25 of 25 with storing on, in 9 KB each. With the older driver all 25067 came back within 83 seconds of a start.

0.8.9 switches it on, allows 2 GB instead of 1, and starts the lists of ready shaders afresh, because they name shaders that were never stored. The report now says `kept N lost M`: how many were ready before this start, and how many of those the driver did not have. M should be 0. The first session after the update still prepares everything once, used ones first and the rest gently. The second one should find it.

**The first session with a new game.** A sharper `native.py test shaders` found one more thing. Shaders that DXVK sees for the first time are converted and written to its file by one thread. It held the file while it converted 32 of them, and took it again at once, so everybody else who had to read a shader waited until the whole queue was done: shaders for the picture, shaders ahead, and the game itself when it made another one. On a PC, 0 to 1 of 1080 new shaders was prepared in a second of play. Now the thread converts first and holds the file only to write, and it is 155 a second. This matters once for every game and every new place in it, not for a game whose shaders are all in the file, as those of God of War are. With the file there, 295 a second are prepared while somebody plays and more than 3000 on a loading screen, so the layer does hold back.

The driver itself works: textures of 64 pixels take 65 MB instead of 375, reading them takes 0.98 of the usual time, and the player reported no faults in the picture.

Another 145 shaders also read a value from a buffer or texture in the preamble, which needs a register too. Changing that is left out as well.

### The goal of 0.9.0: 40 real pictures

The goal for God of War on the Galaxy S24 Ultra is 40 real pictures a second for 95% of the time, for half an hour, at the same size and quality. 0.8.8 drew 23.3. A picture cost 27.1 million turns of the chip, which ran at 637 MHz because of its heat. So 40 pictures need one of these:

| Turns for a picture | Clock | Pictures |
|---|---|---|
| 27.1 million, as with 0.8.8 | 637 MHz, as then | 23.5 |
| 27.1 million | 1000 MHz, the most the chip can do | 37, which was wrong: about 30, see "What 0.9.0 showed" |
| 16 million, 41% less work | 637 MHz | 40 |
| 17 million, 37% less work | 680 MHz | 40 |

The clock alone cannot do it. The work has to shrink by more than a third, or both have to move. These are calculations from one session, not measurements of what is possible.

**Two groups at a time.** Each half of the chip's six cores has 128 calculators for 32 bits, and takes 64 or 128 points at a time. Games write their calculations for groups of 64, because that suits other graphics cards: 8 by 8 points of a picture, 4 by 4 by 4 of a room. The chip does not put two groups into one bundle of 128. In the recorded picture a small fog step has 10240 points with about 740 instructions each and took 15.4 millionths of a second at 680 MHz. That is 723 results in every turn, close to the 768 that 64 calculators in each half would give, out of 1536. All calculation steps together took 20.7 ms of that picture's 39.3.

Since 0.9.0 the driver makes such a shader twice: as written, and for as many neighbouring groups as give 128 points. The second one works out from a point's place which group it belongs to. It is used where the size of a step is known beforehand. Conditions: the groups share no memory, never wait for each other, ask nothing about their neighbours, and need at most 24 registers, so that at least two bundles fit into each half and one can work while the other waits for a texture. Of 255 different calculation shaders of God of War 136 qualify, and all but one of those for rooms. In the recorded picture the steps for rooms took 8.7 of the 20.7 ms and those of 8 by 8 points another 4.5, and nearly all shaders of these two sizes qualify. Of those with 64 points in a row, which took 5.4 ms, fewer than half do.

Mesa's makers found on a relative of this chip that 128 at a time pays for 32-bit work only with room for eight bundles in a core, because fewer hide waiting less well. The fog's shaders have room for six. So the app asks the chip about light and heavy shaders separately.

**Telling the chip less.** Three smaller changes: memory that only the chip uses is no longer kept in step with the processor's caches; before a step or draw the driver only announces the sets of descriptors that changed, not all eight; and unchanged settings are not sent again. In tiles the chip skips draws together with what they set, so there everything is sent as before.

**The phone decides.** After an update and before the first game, `gfxtest64.exe pace` lets two devices do the same work in turns, one with a new way and one with the old. The new way stays only if it is not slower and every byte of the results is the same (`DriverChoice`). It asks three questions: memory, joined groups, and what is sent. Then it times the same work with the driver that came with the phone, as far as that one can run it. The game does not use that result. It is in the report, because it shows what the chip can do.

**How it was checked without a phone.** A program in the small ARM machine records random lists of draws and steps with the real driver, and follows them on a model of what the chip remembers. It found one real fault, a set of descriptors that counted as announced although it came from an earlier list. For joined groups it checks that every step's program fits its group size and that no point is missing. After that fix more than 9000 lists were right, and 3600 more with joined groups, which were three quarters of their steps. No chip has run a joined shader yet, and how much time it saves is not known.

| What | Expected before it was measured |
|---|---|
| Joined groups | Nothing, up to a third of the time for calculations |
| Telling the chip less, and memory | A few percent |
| Both, with a slightly cooler chip | 27 to 31 pictures in the heavy places |

So 40 is not yet in sight from what is known. If the session shows that joining pays, shapes and shadows are next, which take about 41% of a picture.

**What 0.9.0 showed.** Nothing gained: 22 pictures on average in 687 seconds, 87% of them below 28, against 23.3 with 0.8.8 and 22 with 0.8.5. The phone's own test before that session gave the reasons, as new time over old:

| Change of 0.9.0 | Measured on the phone | What happened to it |
|---|---|---|
| Joining light groups | Rooms 0.89, one large step 0.80, small steps 0.96, small textures 1.02 | Faster, but refused by the app because of a fault in the test, see below |
| Joining heavy groups, which was meant for the fog | 1.13 | Slower, rightly refused, taken out of use in 0.9.1 |
| Telling the chip only what changed | Steps 1.00, draws 1.00 | No gain, removed in 0.9.1 |
| Memory out of the processor's caches | Pictures 1.08, textures 1.06, rooms 0.96 | Refused by the app. The sharper test of 0.9.1 found a quarter more time, so 0.9.2 took it out |

So in play nearly everything was as in 0.8.9 (only the sets of descriptors were announced in the new way), and the first session with a new driver prepares all shaders again (7151 of 25067 were ready at its end, `kept 0` as expected).

The fault: one part of the test wrote 128 results to each place, so the last one won, and that depends on the order. Both ways were right and the app read a difference. The test was also too weak in another way. Two devices that do the same in the same way differed by 4 to 8%, because their memory lies elsewhere. 0.9.1 measures twice, the second time with the other way first, and keeps a new way only if it is faster both times and by 1.5% on average.

**What a picture waits for.** The recorded sessions, taken together, show how the time for a picture follows the chip's clock: 63% of it does (95% sure: 52 to 75%), 37% does not. That part, 13 to 16 ms of a picture, is most probably waiting for memory. The fog agrees: 384 small steps take about 6 ms, and more points in a step hardly cost more. Two things follow. At its full 1000 MHz the chip would draw about 30 pictures here, not 37. And 25 ms for a picture leave only 9 for everything else as long as the waiting stays. Neither a cooler phone nor fewer instructions are enough: the waiting has to shrink.

Shares of the recorded picture (39.4 ms): calculations 20.7, the main pass 6.7, shadows 6.2, other passes 3.4, pauses between two pieces of work 1.1, and the rest small passes. Smooth motion adds about 4%. The pauses and the smooth motion are the engine's own, together 7%. The rest is work that the game asks for, made longer by heat and memory. How much shorter another driver would make it is not known: the phone's own one did not run the test.

**The hold at 30** is a choice of the app, not a fault, and not what makes the heavy scenes slow. Counted from the recordings, it cost 0.1 pictures on average with 0.8.5, 0.7 with 0.8.8, and at most 2.5 with 0.8.7. But it was only lifted for games that could almost do 60, so a game able to do 45 would have stayed at 30. Since 0.9.1 the conductor first holds at 40, then at 30, and goes back as soon as the chip has time left. It now counts the clock as well, because a chip with little to do slows down and looks busy.

**Pages of 2 MB (0.9.1).** Before the chip reads or writes, it looks up where a page of memory really lies, and it remembers only the last ones. Its tables know pages of 4 KB, 2 MB and 1 GB. The kernel driver that hands out graphics memory takes it in pieces of at most 1 MB (read in the published source for this chip's generation, not Samsung's own), so all of a game's memory ends up in pages of 4 KB: the shadows of God of War alone in 33,000 of them. Android has another store, `/dev/dma_heap/system`, made for cameras and videos, which hands out pieces of 2 MB while there are any. Apps may use it, and the driver already did for memory it shares. Since 0.9.1 memory that only the chip uses, from 2 MB on, comes from there.

It was the only cause found so far that would explain a part of this size and concern every game. In the small ARM machine the driver took the right memory, gave all of it back, and went on in the usual way when the store was empty, the kernel refused, or the address did not fit. There is no chip in it, so no time. `gfxtest64.exe pace` has three new parts for the phone: shadows of 8192x4096, and reading 256 MB in neighbouring and in scattered places, where each answer tells where to look next. If the phone does not find it faster twice, games do not use it.

`tools/visit.py` can now let the app run these tests, about two minutes, without a game. So the next step is decided by the phone's numbers, before anybody plays.

**What the phone measured with 0.9.1**, new time over old, first and second time:

| | Pages of 2 MB | Memory out of the processor's caches | Joined light groups |
|---|---|---|---|
| Pictures | 1.16, 1.16 | 1.23, 1.26 | 0.98, 1.01 |
| Large shadows, drawing | 1.11, 1.09 | 1.02, 1.06 | 1.04, 0.99 |
| Small textures | 1.05, 1.06 | 1.12, 1.22 | 1.00, 0.97 |
| Rooms | 0.99, 0.98 | 0.98, 1.00 | 0.86, 0.87 |
| One large step | 1.00, 1.00 | 1.00, 1.00 | 0.79, 0.79 |
| Small steps | 1.01, 1.01 | 1.02, 0.71 | 0.96, 0.97 |
| Reading 256 MB, neighbours | 0.77, 1.58 | 0.83, 1.34 | 0.80, 1.31 |
| Reading 256 MB, scattered | 0.85, 1.49 | 0.83, 1.32 | 0.64, 1.33 |

- **Pages of 2 MB did not help**, and the app does not use them. But the test compared two things at once: that memory also lacked the property of being coherent with the processor's caches, which the second column shows to be worth a quarter in pictures. 0.9.2 gives it that property, and the app asks once more by itself after the next update. From both columns together a few percent could be left in pictures and textures, which would be about 2% of a picture of God of War. If it is not faster then, the idea is dropped. Which pages the store really handed out is not known: the chip was no faster at scattered reading, as it should have been with 2 MB.
- **Memory out of the processor's caches is slower**, against what this page said about it. It was never used in play, because the app refused it both times. Removed.
- **Joined light groups are faster every time**, and are used since 0.9.1. Most of the fog's shaders are heavy ones and not among them, so 1 to 2% of a picture is expected, too little to notice.
- **Where memory lies matters more than any of these.** Whichever way it had, the first of two devices read 256 MB in 1.3 to 1.5 times less time than the second. Not explained yet. A game's textures and shadows may lie well or badly in the same way.

### What the report of 0.9.1 showed, and what was wrong before

The third session with a full report: 598 s, 25 pictures on average, 96% of the seconds below 38, the chip at 629 MHz from the fifth minute. It was read again from the start, together with all 39 recordings, and with the measuring itself in doubt.

**The bar and the report showed the wrong heat.** They showed the battery's. In 4612 seconds under full load, Android's own number for how near it is to slowing the phone down (`getThermalHeadroom`, 1 is where it slows down hard) explains 56% of the differences in the chip's clock, the battery's heat 24%, and beside the first the second adds nothing:

| Headroom | Clock most of the time |
|---|---|
| about 0.59 | 1000 MHz |
| 0.65 | 903 MHz |
| 0.70 | 870 MHz |
| 0.80 to 0.89 | 680 MHz |
| 0.90 to 0.99 | 629 MHz and less |

The clock was the same whether the battery had 20 to 29 or 33 to 40 degrees. In one session a cooler took the battery from 37 to 32 degrees within 20 seconds: headroom stayed at 0.97 to 0.99, and the game became no faster. So a cooler on the battery does not cool what holds the chip back. Since 0.9.3 the bar shows HEAT, this number in percent, and the report has it for every minute. If a better place for the cooler took it from 94 to 73, the clock would be about 900 instead of 629 MHz, and a picture 20 to 26% shorter. That is calculated from the table, not tried.

**The test could not see what small steps cost.** God of War sends about 560 small calculations for a picture, about 384 of them for fog. In the recordings each takes 3 to 12 millionths of a second however few points it has, as if each waited for the one before, although DXVK leaves that wait out for this game. In `pace` 128 small steps took 2.2 times as long as the same points in one step. But there they all write into one buffer, so DirectX demands the wait, and "telling the chip less brings nothing" was measured only for that case. The recordings may mislead too: the driver's time marks around every step could make the steps wait. Since 0.9.3 `pace` has these parts, for the report only:

| Part | What it is | What it answers |
|---|---|---|
| `free` | Small steps that may overlap | As long as `steps`: the chip never overlaps them, and joining pays. As short as `whole`: nothing to gain |
| `same` | `free` with nothing told in between | How much of it is the telling |
| `gather` | One step in which every group finds its own constants | What a driver that joins them would reach |
| `plain`, `told` | 1024 tiny draws, without and with new constants | The same question for draws |

If joining pays, 4 to 5 of the 39 thousandths of a second of a picture are the most it could bring. It is not built before the chip has answered.

**The chip's answer (2026-12-29, 0.9.4 on the test phone, no game).** Millionths of a second for one small step, average of ten rounds:

| | `steps` | `free` | `same` | `gather` |
|---|---|---|---|---|
| Original groups | 20.5 | 16.1 | 15.4 | 9.0 |
| Joined groups (`w`, in use since 0.9.1) | 19.8 | 11.4 | 10.8 | 8.3 |

So the chip does overlap small steps when it may, and `w` already makes those 29% shorter. A driver that joined whole steps would save another 3 millionths for each, some 1.7 of 39 thousandths for the 560 steps of a picture, if every one of them could be joined. That is 4% at the very best for a difficult change, so it is not built. Telling the chip less brings half a millionth for a step, and less than a tenth for a draw.

**Pages of 2 MB are answered too, and the answer is no.** Now with the same coherence as the usual memory, pictures took 1 to 7% longer with them, and reading from scattered places 42 to 47% longer, where they should have helped most. The first question had come out like that as well. **Skipping what is hidden** made no difference in `pace` (0.97 and 1.07 of the old time, so the app leaves it off): a game that hides more, or draws longer shaders behind others, could still gain, but nothing shows that it does.

**Skipping what is hidden was turned off in the longest pass.** The chip keeps a coarse picture of the depth and skips hidden points 64 at a time. Mesa turned that off for the whole pass, and for the next ones, at the first draw whose pixels write into a buffer (games do that to learn which textures they need), with the note "TODO". In God of War this happened at the second or thirteenth draw of the pass that takes 6.6 of 39 thousandths of a second. Such a draw has to do without, but the others do not:

- a draw that does not write depth cannot make the coarse picture wrong;
- one that does write it makes its way known to the driver, which already gives the picture up at the end of the pass if the chip did not learn it. This is used only where a whole pass is recorded in one place.

`hidden.cpp` in the small ARM machine checks this: random draws in three passes with the real driver, a model of what the chip keeps, and beside it what is really true. Of 8201 draws 4336 could skip instead of 2227 in 0.9.3, none wrongly, none lost it. Since 0.9.4 it is 3847, see "What the driver got wrong". With the protection at the end of the pass taken out on purpose, it found 8 wrong ones. The way has the letter `h`, a part of its own in `pace` (`hidden`), and the phone decides. How much it brings in a game is not known: pixels behind others were already skipped one by one, and if the game draws this pass with the comparison "equal", the chip cannot use the coarse picture there at all.

**Corrected numbers.** "37% of a picture does not follow the clock" came from comparing whole sessions. From 35 steps of the clock within sessions it is about 29%, with a wide margin (8 to 52%), so the full clock gives about 32 pictures, not 30. The driver that came with the phone never ran `pace` because it lacks `VK_KHR_load_store_op_none`, which DXVK 3.2.1 needs.

**Three faults of our own, found on 2026-12-29 and corrected in 0.9.4.** `visit.py` never collected a crash: a phone with a second user (Samsung's Secure Folder) answers a computer's question for the app's number with an error, and the file held only that. The library that shows every picture was built without optimization in the builds that are played. How much that cost is not measured. And on a phone that does not tell how busy its graphics chip is, a game that was once held at 30 stayed there for ever, because the app took "unknown" for "busy". Now it tries the next speed from time to time, more and more rarely if that fails. In the simulation this is as good as knowing: 11 instead of 10% slow seconds in a heavy game, 74 and 74% in a too heavy one. The driver's own test also runs with the usual options now, no longer with those of the game that happens to be started first after an update.

**A session with the older driver.** On 2026-12-29 the user played a build that another tool had made from 0.9.3 (branch `codex/playcrest-audit`, never merged): 20 pictures in 125 s, falling from 26 to 9 from the first to the third minute. The graphics chip was only 56% busy at the end, so it was not what held the game back. Some 7000 pieces of memory a second had to be fetched back, and headroom was 1.00, the strongest slowing-down that Android reports. The report also said `driver: older` although the build held the same driver file as 0.9.3, and nothing in it could tell whether the driver's test had failed or the game had crashed with it. One session of two minutes does not show which change was to blame. What followed for this project are the two ways back described under **Recovery** and the reason in the report's first line. The test itself is shorter too: each question now times only what it can change, because reading 256 MB all over took most of its half minute on the phone.

**What the driver got wrong.** The same evening the driver's changes since 0.9.1 were read again by someone looking only for faults. With all old ways it does what the accepted 0.9.1 did, so the changes themselves cannot fail the deciding tests. Four places were weak all the same and are corrected in 0.9.4, before any phone ran them in a game:
- Large pages: memory asked for with an alignment, as VKD3D-Proton does for every DirectX 12 buffer, missed both the large pages and the coherent kind that replaces them. That kind had made a picture a quarter slower on the test phone.
- Large pages: pictures that the processor may write into (OpenGL through zink) got the memory for the chip alone, which the driver probably cannot reach then. They get the other kind now. The driver also checks that the kernel did what was asked, and stops asking a phone that only refuses.
- Hidden points: a pass that began with a draw whose pixels write into a buffer and that also wrote depth left its coarse picture to later passes, although the chip may never have learned the way. They start without it now, which is why fewer draws can skip. No wrong draw was ever found, also not with half of the draws showing nothing, so this is caution and not a found fault.
- Hidden points: a recorded list played after such a draw knew nothing of it. DirectX games do not do that here, Vulkan games could.

The phone's own test now draws this half too: a second pass with depth the other way round, begun by a draw that writes depth and a buffer, and a third one that goes on with what is left. The names of prepared shaders stay the same, so nothing has to be prepared again.

**The first session with 0.9.4.** On 2026-12-30 it started at the first try, without the crashes of the evening before, and drew 24 pictures on average in 312 s. The same six minutes of 0.9.1 had about 26, at another place in the game. The chip was 99% busy at 629 MHz, with headroom 0.92 to 0.95 from the third minute. `kept 0` again: the session with the older driver had replaced the list of prepared shaders. So nothing was gained, as expected, and nothing was lost that can be told from chance.

**What the phone's own driver could show.** All numbers so far compare our driver with itself. Nobody has published a measurement of Qualcomm's driver against Turnip in DirectX games on this chip, and the two tests on the chip before it, in other programs, disagree. A developer of Turnip who compared recordings of games draw by draw says it is sometimes faster and sometimes noticeably slower, without numbers. So this phone has to answer.

DXVK 3.2.1 refuses the phone's driver (512.762.1, Vulkan 1.3). It names only the first missing thing, but it asks in a fixed order, so everything before it is there. A [public report of the same driver](https://vulkan.gpuinfo.org/displayreport.php?id=53683) shows the rest: three extensions, `VK_KHR_load_store_op_none` (there under its older name), `VK_KHR_maintenance5` and `VK_KHR_maintenance6`. What DXVK uses of them can be made from older commands, and `app/src/main/cpp/missing_parts.h` does that. On a PC, with these parts and everything else that the phone's driver lacks hidden from DXVK, all pictures are the same as without (`engine/native.py test missing`).

This is for a measurement only. A visit with the cable runs `gfxtest64.exe pace alone` with our driver, with the phone's one, and with the phone's one and DXVK's own way for tiles, there and back again, in less than a minute. The chip's clock is read while it works, and `tools/drivers.py` makes a table that marks work where the two did not draw the same. If the phone's driver stops in one kind of work, that one is left out and the rest is still measured. No game can choose this driver, for good reasons: DXVK's makers do not support it, and there are reports of [missing buildings](https://github.com/doitsujin/dxvk/issues/6077) and [frozen animations](https://github.com/doitsujin/dxvk/issues/4619) with it. What the numbers decide:
- The phone's driver needs clearly less time for some kind of work, 15% or more at the same clock: that kind is where our driver can still learn, and only there is it worth looking at what the other one does.
- About the same everywhere: the chip is used as well as its maker does it. What is left is heat and the game's own work.

**First try, 2026-12-30: no answer yet.** With the lent parts DXVK took the driver, but the driver then refused the device with `VK_ERROR_FEATURE_NOT_PRESENT` (-8), ten times out of ten, although it reports every feature that was asked for. Why is not known. [One report](https://github.com/KhronosGroup/Vulkan-ValidationLayers/issues/13564) of the same error comes from another variant of this phone (SM-S928B) with the same driver number, for requests with synchronization2 or maintenance4 in Vulkan 1.3's collection of features. There the requests worked when each ran in a program of its own, so it may be another fault. 0.9.6 has every new piece of memory cleared before the driver is loaded, shows only the kind of queue that our own driver has too, writes down all that is asked for, and asks twice. After that it looks for what is refused, one extension, structure and switch after the other, and says its name or number; the collection is first tried as single features, which leaves nothing out. If a switch had to go that DXVK needs, the speed is a hint only. The chip is also warmed up first now, because the first three parts ran at 231 MHz.

**What it means for 40.** Neither the heat nor the work alone is enough. Clock at 900 MHz gives about 31 pictures; with 10 to 15% less work on top 34 to 36. The rest has no known source yet.

So nothing measured so far brings 40 pictures into reach. The second and third session with 0.9.0 confirmed one thing: `kept 7573 lost 0` and `kept 7624 lost 0`, so prepared shaders now stay.

Ideas are kept only with a result. Each has a test, and a point at which it is dropped:

| Idea | Why it could work | Test | Dropped if |
|---|---|---|---|
| Hold and shade by trial (the conductor) | See above | The same place in a new heavy game, on and off, 10 minutes each | Fewer than 5 points less slow seconds, or marks that players notice |
| Keep translated code between starts | FEX translates a 64-bit game anew at every start. [Since version 2609](https://fex-emu.com/FEX-2609/) it can keep the result. Built in, with the older version as the way back | **Measure** (`newcode`: not kept, kept, started again), then slow pictures in the first five minutes, second start against first | No fewer of them, or a crash that the older version does not have |
| Shade by what the eye sees | A map made from the last picture: full detail only where there is some. On four pictures from play, 58% less shading with an error of 38 dB. The same step everywhere saved 50% with 35 dB | Only after lighter shading has shown a gain at all: work for a picture with both | Less than 3 points better than the same step everywhere |
| Picture size that follows the load | In many games pixels are the largest part of the work, though not in God of War, and today their number changes only between starts | First on a PC: DXVK draws into a part of its pictures, compared pixel by pixel | Any game of the engine samples draws wrongly |
| Shaders before the first start | They are in the game's files, and the app looks through those anyway | Share of shaders found that a session really used | Under half |
| Order of memory only where threads meet | Keeping x86's strict order costs every translated program | **Measure** first, then the tests of Wine | A single wrong result |

Looked at and left out: a direct way for DirectX calls of 32-bit programs, like the one for 64-bit ones. Windows has no such mix for them, and in the recording above the processor was not what held the game back.

### Comparing fairly

Playcrest is only better than another emulator where this says so, whoever wins:

- the same phone, game, save, place and way through it, the same resolution and settings, and no pictures in between in either;
- 20 minutes without a cable, after the phone has cooled to the same temperature, in turns A, B, B, A;
- the pictures counted by Android, not by the apps;
- reported together: pictures per second in nine of ten seconds, power for a picture, the time to the first picture, and faults in picture and sound.

## Measuring without playing every game

| Level | What it shows | State |
|---|---|---|
| Unit tests | The app's decisions, with real log lines and sample folders | Runs with every build |
| **Check everything** in the app | One yes or no for each thing games need: DirectX, video, sound, .NET, secure connections and more | Built. Passes on a Galaxy S24 Ultra |
| Wine's own tests | Thousands of checks of how Windows behaves, compared with a run on real Windows | Next |
| Library coverage | Which functions that games ask for are missing in Wine, from the files alone | Next |
| **Measure** in the app | How fast the engine is without a game: translated code, drawing commands, the graphics chip and memory, for 32 and 64 bits. Work on speed is judged by these numbers first | Built. Run on a Galaxy S24 Ultra |
| One game for each engine | That the layers work together | After those |
| New heavy games, one at a time | That a game nobody prepared for runs well. God of War is the first | Now |
| Random sample | The number for the goal | Before each larger version |

**Measuring belongs to play, not before it.** Trying one change after the other on a phone takes most of the time of development, and repeated starts fill the phone's memory, which falsifies the next one. So changes are made and tested on the computer, several go into one build, and the app itself records every session. Its page for a game can send the last one as a short text (`play/SessionReport.kt`): speed, heat, power and memory for every minute, the last seconds, and why Android ended the app if it did. That needs no cable, and nothing leaves the phone unless the player sends it.

The cable is for one short visit, `python tools/visit.py`: at most three minutes, no game is opened, one visit per half day. It reads the recordings, the app's log and the phone's heat and memory, copies the saved games, removes leftovers, installs the build and sees that it opens. In the first three days there were about 59 installs on one phone, which cost its owner far more time than it brought knowledge.

**The first public version** comes after three new heavy games in a row that run well on the first try: started with Play and no settings, at least 30 real pictures per second in nine of ten seconds, the right picture and sound, working controls, and no crash. A game that needed a fix does not count, and the next one has to be new again. Three games show that the version is ready for others to try. They do not show the 90%, which still needs the random sample.

For a first try the app has to react during the first session. The conductor does that for the speed limit and the shading. The size of the picture still changes only at the next start.

## Order

Sorted by how many games each step opens, and what it depends on.

| | Step | Opens |
|---|---|---|
| 0 | Check on the phone what is built but not tried. Done for OpenGL, DirectDraw, .NET and video. Left: a launcher's windows, typing, setup programs, controllers, and automatic settings and the repair with real games | Everything below stands on it |
| 1 | A start that repairs itself | Games that miss a library or crash with the fast translation. Built, tried so far only with sample programs |
| 2 | Typing into Windows programs, and installers (`setup.exe`) | Games that come as an installer, and sign-in windows. Built, tried so far only with a sample program on the Android emulator |
| 3 | Store clients inside Playcrest, with the player's own account, Steam first | The largest group: owned games that need their store running |
| 4 | Wine's own tests on the phone, and fixes by how many games ask for each part | Faults nobody has reported yet |
| 5 | Controllers for games without XInput, and real Bluetooth and USB ones | Older and Japanese games. Built, tried so far only in parts on the Android emulator |
| 6 | Speed for all: the table of ideas above, from top to bottom | The second number, 30 pictures per second |
| 7 | Phones without Adreno | More phones, not more games |

Step 3 is the least certain one. Steam's client is a large program with a browser inside, and it changes often.
