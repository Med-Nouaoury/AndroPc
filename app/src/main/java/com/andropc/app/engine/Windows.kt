package com.andropc.app.engine

import android.app.ActivityManager
import android.content.Context
import android.os.Build
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import com.andropc.app.library.DriveState
import com.andropc.app.library.Installed
import com.andropc.app.library.deleteTree
import com.andropc.app.pe.CpuArch
import com.andropc.app.plan.LibraryCheck
import com.andropc.app.plan.LogFindings
import com.andropc.app.plan.LogReader
import com.andropc.app.plan.Need
import com.andropc.app.plan.NeedsReport
import com.andropc.app.plan.Redistributable
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.Gamepad
import com.andropc.app.play.ChipTimes
import com.andropc.app.play.Complaints
import com.andropc.app.play.GameMessage
import com.andropc.app.play.GraphicsMemory
import com.andropc.app.play.ChipStops
import com.andropc.app.play.Driver
import com.andropc.app.play.LargeBuffers
import com.andropc.app.play.LaterMemory
import com.andropc.app.play.Layer
import com.andropc.app.play.Live
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Screen
import com.andropc.app.play.SleepingMemory
import com.andropc.app.play.Translator
import com.andropc.app.play.screenMode
import java.io.File
import java.io.IOException
import java.util.concurrent.Callable
import java.util.concurrent.ExecutionException
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger
import org.tukaani.xz.XZInputStream

/** Runs Windows programs through Wine. Inside it, Box64 translates 32-bit programs and FEX translates 64-bit ones. */
class Windows(
    private val context: Context,
    private val options: PlayOptions = PlayOptions(),
    private val auto: Set<AutoSetting> = emptySet(),
) {
    // Wine's files name these two folders, see PATHS in engine/wine.py.
    private val wine = File(context.filesDir, "wine")
    private val temp = context.cacheDir

    private val drive = File(context.filesDir, "windows")
    private val driveC = driveC(context)

    /** Holds the version of Wine that made [drive]. Without it a half-made folder is thrown away. */
    private val ready = File(drive, "andropc-ready")

    /** Holds 1 when 32-bit programs work with errors for division by zero, otherwise 0. */
    private val division = File(drive, "andropc-division")

    private val keptCode = KeptCode(keptCode(context))

    /** Only there when the newer translator for 64-bit programs did not work on this phone. See [chooseTranslator]. */
    private val needsOlder = File(drive, "playcrest-older-translator")

    /** Exists when [checkSleepingMemory] failed. */
    private val keepsMemory = File(drive, "playcrest-keeps-memory")

    /** Holds the [DriverChoice] for this phone, or [OLDER_DRIVER]. See [chooseDriver]. */
    private val driver = File(drive, "playcrest-driver")

    /** Whether the game itself runs now, and not one of the app's own tests before it. */
    @Volatile
    var gameRuns = false
        private set

    /** Holds the version of the app that filled [drive] with its DirectX and controller libraries. */
    private val libraries = File(drive, "andropc-libraries")

    /** Holds the installers from games' folders that have run in [drive]. */
    private val installed = File(drive, "andropc-installed")

    /** The names under which Wine looks for Vulkan and for PulseAudio, and what the app has for them. */
    private val playLibraries = mapOf(
        File(wine, "lib/libvulkan.so.1") to "libwindowsvulkan.so",
        File(wine, "lib/libpulse.so") to "libwindowsaudio.so",
    )
    private val dotnet = File(wine, "share/mono")
    private val home = File(context.filesDir, "home")
    private val unix = File(wine, "lib/wine/aarch64-unix")
    private val programs = File(context.applicationInfo.nativeLibraryDir)
    // Not in the cache, which Android empties when the phone is full.
    private val screen = File(context.filesDir, "screen")
    private val live = File(temp, "live")

    /** Runs a small Windows program, for 32 and for 64 bits, that checks its own results. Blocks for up to minutes the first time. */
    fun selfTest(onProgress: (EngineTest) -> Unit): EngineTest = synchronized(oneAtATime) {
        if (!available) return@synchronized EngineTest.NotOnThisCpu
        val log = StringBuilder(describePhone())
        try {
            val last = prepare(log) { onProgress(if (it is PlayState.Installing) EngineTest.Installing(it.percent) else EngineTest.Running) }
                ?: run(Step("Windows itself", 60, "cmd.exe", "/c", "ver"), log).takeIf { it.exitCode != 0 }
                ?: check32Bit(log).takeIf { it.judge() !is EngineTest.Passed }
                ?: check64Bit(log)
            ProgramRun(last.exitCode, last.milliseconds, log.toString()).judge()
        } catch (e: IOException) {
            EngineTest.Failed("$log${e.stackTraceToString()}")
        } finally {
            stopAll()
        }
    }

    /**
     * Runs small programs that check one by one what games need from Windows, see engine/needs. A need that
     * does not work yet does not stop the others. [onReport] gets the outcome unless the player stops the check.
     */
    fun needsTest(onProgress: (PlayState) -> Unit, onReport: (NeedsReport) -> Unit) = play(onProgress) { log ->
        var report = NeedsReport(emptyMap())
        fun add(need: Need, run: ProgramRun) {
            report += NeedsReport(mapOf(need to (run.judge() is EngineTest.Passed)))
        }
        // Called by name, so that each program is run only when the player has not stopped the check.
        val programs = listOf<() -> ProgramRun>(
            { check32Bit(log).also { add(Need.WINDOWS_32, it) } },
            { check64Bit(log).also { add(Need.WINDOWS_64, it) } },
            { graphics(Need.DIRECTX_9, log, "gfxtest.exe").also { add(Need.DIRECTX_9, it) } },
            { graphics(Need.DIRECTX_11, log, "gfxtest64.exe", "11").also { add(Need.DIRECTX_11, it) } },
            { graphics(Need.DIRECTX_12, log, "gfxtest64.exe", "12").also { add(Need.DIRECTX_12, it) } },
            { needs(32, log).also { report += NeedsReport.ofProgram(it.output) } },
            { needs(64, log).also { report += NeedsReport.ofProgram(it.output) } },
        )
        lateinit var last: ProgramRun
        for (program in programs) {
            last = program()
            if (stopReport != null) return@play last
        }
        log.append(report.write())
        onReport(report)
        if (report.passed) last else ProgramRun(1, last.milliseconds, "")
    }

    /** Measures the engine without a game, for 32 and for 64 bits, see engine/speedtest. The numbers are in the log. */
    fun speedTest(onProgress: (PlayState) -> Unit) = play(onProgress) { log ->
        val runs = listOf("speedtest.exe" to 32, "speedtest64.exe" to 64).map { (name, bits) ->
            if (stopReport != null) return@play ProgramRun(null, 0, "")
            run(Step("speed, $bits bits", SPEED_SECONDS, context.unpackAsset("engine/$name", File(home, name)).path, graphics = true), log)
        }
        runs.find { it.judge() !is EngineTest.Passed } ?: keepsCode(log)
    }

    /** How fast new code of a game gets to run: without the kept one, while it is kept, and at the start after that. */
    private fun keepsCode(log: StringBuilder): ProgramRun {
        val program = File(home, "speedtest64.exe").path
        val kept = File(drive, "drive_c/$CODE_FOLDER-test")
        kept.deleteRecursively()
        val keep = mapOf("FEX_DISKCACHE" to "1", "FEX_APP_CACHE_LOCATION" to windowsPath("$CODE_FOLDER-test") + "\\")
        val runs = listOf("not kept" to mapOf("FEX_DISKCACHE" to "0"), "kept" to keep, "started again" to keep).map { (name, extra) ->
            if (stopReport != null) return ProgramRun(null, 0, "")
            run(Step("speed of new code, $name", 30, program, "code", extra = extra), log)
        }
        kept.deleteRecursively()
        return runs.find { it.judge() !is EngineTest.Passed } ?: runs.last()
    }

    /**
     * Only does what else would come before the first game after an update: makes the Windows folder ready and finds out which
     * ways are right for this phone. For tools/visit.py, so that this does not need a game nor its player's time.
     */
    fun chooseWays(onProgress: (PlayState) -> Unit, soFar: (String) -> Unit) = play(onProgress) { log ->
        measurePhonesDriver(log, soFar)
        val text = if (driver.exists()) driver.readText() else OLDER_DRIVER
        log.append("chosen: ${DriverChoice.read(text).describe()}\n")
        ProgramRun(0, 0, "result=ok")
    }

    /**
     * How fast the driver that came with the phone does the same work as the app's own one. No game uses it: it only shows what
     * this chip is able to do, and so what is still to be gained. What it lacks for DXVK is lent to it, see missing_parts.h.
     * tools/drivers.py makes a table of it. [soFar] gets the log after every run.
     */
    private fun measurePhonesDriver(log: StringBuilder, soFar: (String) -> Unit) {
        val program = context.unpackAsset("engine/gfxtest64.exe", File(home, "gfxtest64.exe")).path
        // Lighter shading is the app's own doing and only one more thing that a strange driver may not like.
        val own = mapOf("ANDROPC_SHADING" to "off")
        val phones = own + mapOf("ANDROPC_VULKAN" to PHONES_DRIVER, "ANDROPC_LENT" to "1")
        // DXVK has a way of its own for this driver, which the app turns off for games because Turnip does better without.
        val inTiles = phones + ("DXVK_CONFIG" to "dxvk.tilerMode = True")
        val end = System.nanoTime() + PHONES_DRIVER_SECONDS * 1_000_000_000L
        // When one hangs, only that program is ended. If all of Windows started anew, its desktop would do so with this driver.
        fun test(name: String, extra: Map<String, String>, vararg words: String) =
            run(Step(name, 15, program, *words, graphics = true, extra = extra, check = true, explain = false), log).also { soFar(log.toString()) }
        // Reading memory all over takes most of the time and says more about where the memory lies than about the driver.
        val without = linkedSetOf("scattered")
        var failures = 0
        fun goesOn() = stopReport == null && failures < 4 && System.nanoTime() < end
        // Ours first: the first program after the start also starts the desktop, and that opens OpenGL with the same driver.
        test("own driver, DirectX 11", own, "11", "2")
        if (goesOn()) test("phone's driver, DirectX 11", phones, "11", "2")
        // There and back, so that the heat of the later runs is shared by all.
        for ((name, extra) in listOf("own driver" to own, "phone's driver" to phones, "phone's driver in tiles" to inTiles).let { it + it.reversed() }) {
            for (attempt in 1..2) {
                if (!goesOn()) break
                val output = test("$name alone", extra, "pace", "alone", without.joinToString(",")).output
                if ("result=ok" in output) break
                failures++
                // It stopped in the part that was named last. The others can still be measured.
                DriverChoice.lastPart(output)?.let(without::add)
            }
        }
        // What the tests drew says nothing about a game.
        GraphicsMemory.forget()
    }

    private fun graphics(need: Need, log: StringBuilder, program: String, vararg arguments: String): ProgramRun {
        val file = context.unpackAsset("engine/$program", File(home, program))
        return run(Step("$need", 60, file.path, *arguments, graphics = true, debug = GAME_DEBUG), log)
    }

    private fun needs(bits: Int, log: StringBuilder): ProgramRun {
        val end = if (bits == 64) "64.exe" else ".exe"
        context.unpackAsset("engine/needsnet$end", File(home, "needsnet$end"))
        val program = context.unpackAsset("engine/needs$end", File(home, "needs$end"))
        return run(Step("needs of games, $bits bits", NEEDS_SECONDS, program.path, graphics = true), log)
    }

    /**
     * Runs a game until it ends or [stop] is called. [program] is inside [folder], with / between the names. What it needs
     * besides Windows, and any of [libraries], is first installed from the folder if that has the installers. With [explain],
     * Wine also writes down what the game asks it about cards and screens, for one that did not accept them. That ends with the
     * first pictures: a game that draws has accepted them, and the end of its log is for other things.
     */
    fun play(folder: File, program: String, libraries: Set<String> = emptySet(), kept: KeptLog? = null, explain: Boolean = false, onProgress: (PlayState) -> Unit) = play(onProgress) { log ->
        val place = Place(folder)
        val file = File(folder, program)
        log.append("$file, ${file.length()} bytes\n")
        if (!division.exists()) {
            val simple = check32Bit(log)
            if (stopReport != null) return@play simple
        }
        val added = addRedistributables(place, file, libraries, log, onProgress)
        // Looking through a large game takes a while, and the player may have stopped it meanwhile.
        if (stopReport != null) return@play added ?: ProgramRun(null, 0, "")
        val before = Screen.frames()
        var draws = false
        val leaveOut = { line: String ->
            draws = draws || (Screen.frames() > before + 100 && !Screen.showsWindows())
            draws && GRAPHICS_NOTES.any { it in line }
        }
        // Some games start through a small program that hands over to the real one.
        run(Step("game", DAY_SECONDS, place.path(program), folder = File(place.unix, program).parentFile!!, graphics = true, debug = GAME_DEBUG + if (explain) GRAPHICS_DEBUG else "", extra = keepCode(keptCode.of(folder)), kept = kept, leaveOut = leaveOut.takeIf { explain }), log) {
            runningPrograms().any(::isPlayersProgram)
        }
    }

    /**
     * Runs a setup program in its own windows, where the player answers it, until it and all that it starts have ended.
     * The games it left on drive C are in the outcome, also when the player stopped it.
     */
    fun install(folder: File, program: String, onProgress: (PlayState) -> Unit): PlayState.Ended {
        var before: DriveState? = null
        val end = play(onProgress) { log ->
            val place = Place(folder)
            log.append("setup program: ${File(folder, program)}\n")
            if (!division.exists()) {
                val simple = check32Bit(log)
                if (stopReport != null) return@play simple
            }
            before = DriveState.of(driveC)
            val path = place.path(program)
            val command = if (program.endsWith(".msi", ignoreCase = true)) arrayOf("msiexec.exe", "/i", path) else arrayOf(path)
            run(Step("setup program", DAY_SECONDS, *command, folder = place.unix, graphics = true, debug = GAME_DEBUG), log) {
                runningPrograms().any(::isPlayersProgram)
            }
        }
        val games = try {
            before?.let { DriveState.of(driveC).since(it) }.orEmpty()
        } catch (_: IOException) {
            emptyList()
        }
        return end.copy(log = end.log + games.joinToString("") { "installed: ${it.title}, ${it.folder}, ${it.program}\n" }, installed = games)
    }

    /**
     * What Windows calls the files in a game's [folder]. A game that a setup program put on drive C stays where it is, because
     * the registry names that place. Any other gets a drive, and there a folder: on a PC a game is never at the start of a drive,
     * and some games then do not find their own files.
     */
    private inner class Place(val folder: File) {
        private val onDriveC = folder.startsWith(driveC)

        /** The folder as programs are started in it. */
        val unix = if (onDriveC) folder else File(context.filesDir, "games/$GAME_FOLDER")

        init {
            if (!onDriveC) {
                link(File(drive, "dosdevices/$GAME_DRIVE"), unix.parentFile!!)
                link(unix, folder)
            }
        }

        fun path(program: String): String {
            val start = if (onDriveC) "C:/${folder.relativeTo(driveC).path}" else "$GAME_DRIVE/$GAME_FOLDER"
            return "$start/$program".replace('/', '\\')
        }
    }

    /** Writes down which Windows the next programs see. Wine reads it from its registry, which is a text file while nothing runs. */
    private fun chooseVersion() {
        val file = File(drive, "user.reg")
        if (!file.exists()) return
        fun changed() = WindowsRegistry.withVersion(file.readText(Charsets.ISO_8859_1), options.windows.key)
        if (changed() == null) return
        // A running Wine would write its own over it.
        stopAll()
        val text = changed() ?: return
        // The registry must not be lost when Android closes the app in this moment.
        val new = File(drive, "user.reg.new")
        new.writeText(text, Charsets.ISO_8859_1)
        new.renameTo(file)
    }

    /** Returns the last installer that ran. One that has run stays noted in the Windows folder and does not run again. */
    private fun addRedistributables(place: Place, file: File, libraries: Set<String>, log: StringBuilder, onProgress: (PlayState) -> Unit): ProgramRun? {
        val arch = LibraryCheck.read(file)?.arch ?: return null
        fun missing() = LibraryCheck.missing(file, ::librariesOf) + (libraries - librariesOf(arch))
        val missing = missing()
        if (missing.isEmpty()) return null
        log.append("not in Windows or beside the game: ${missing.joinToString()}\n")
        val done = if (installed.exists()) installed.readLines().toSet() else emptySet()
        var last: ProgramRun? = null
        for ((kind, installer) in Redistributable.find(place.folder, missing, arch)) {
            val note = "${installer.length()} ${installer.path}"
            if (note in done || stopReport != null) continue
            onProgress(PlayState.Adding(kind))
            val path = place.path(installer.relativeTo(place.folder).path)
            val command = if (installer.extension.equals("msi", ignoreCase = true)) arrayOf("msiexec.exe", "/i", path, "/qn") else arrayOf(path, *kind.quiet)
            last = run(Step("$kind for the game", REDISTRIBUTABLE_SECONDS, *command), log)
            if (last.exitCode == null) stopAll()
            if (stopReport == null) installed.appendText("$note\n")
        }
        if (last != null) log.append("still missing: ${missing().joinToString().ifEmpty { "nothing" }}\n")
        onProgress(PlayState.Starting)
        return last
    }

    /** The names of the libraries that programs for [arch] find in Windows, in small letters. */
    private fun librariesOf(arch: CpuArch): Set<String> {
        val is32 = arch == CpuArch.X86
        val places = listOf(File(wine, if (is32) "lib/wine/i386-windows" else "lib/wine/aarch64-windows"), File(drive, "drive_c/windows/${if (is32) "syswow64" else "system32"}"))
        // Here lie those that programs ask for together with a version.
        val versioned = File(drive, "drive_c/windows/winsxs").listFiles().orEmpty().filter { it.name.startsWith(if (is32) "x86" else "amd64", ignoreCase = true) }
        return (places + versioned).flatMapTo(mutableSetOf()) { it.list().orEmpty().map(String::lowercase) }
    }

    private fun play(onProgress: (PlayState) -> Unit, program: (StringBuilder) -> ProgramRun): PlayState.Ended = synchronized(oneAtATime) {
        val log = StringBuilder(describePhone())
        if (!available) return@synchronized PlayState.Ended(false, "${log}the engine needs an ARM64 processor")
        try {
            if (!Screen.listen(screen.path)) throw IOException("the screen could not start")
            stopReport = null
            var last = prepare(log, onProgress)
            if (last == null) {
                // Windows looks for the graphics chip when it starts, so it has to start again with these libraries.
                stopAll()
                playLibraries.forEach { (name, library) -> link(name, File(programs, library)) }
                addLibraries(log, onProgress)
                chooseVersion()
                if (keepsMemory.exists()) SleepingMemory.read("Playcrest aside: off, its test failed on this phone")
                keptCode.trim()
                // Named in engine/gamepad/gamepad.c.
                Gamepad.connect(File(drive, "drive_c/windows/andropc-gamepad"))
                Live.connect(live)
                val mode = options.screenMode(context, auto)
                log.append("Windows screen: ${mode.width}x${mode.height}, ${mode.hertz} Hz, at most ${options.speedLimit} pictures per second\n")
                if (options != PlayOptions()) log.append("options: ${options.toJson()}\n")
                if (auto.isNotEmpty()) log.append("set by the app: ${auto.joinToString()}\n")
                onProgress(PlayState.Starting)
                // What the app's own checks have written says nothing about the game.
                Complaints.forget()
                GameMessage.forget()
                LargeBuffers.forget(canHelp = ownDriver() != null)
                ChipStops.forget()
                val before = Screen.frames()
                if (options.chipTimes) chipTimes = ChipTimes.open(File(temp, "chip-times"))
                gameRuns = true
                last = program(log)
                log.append("pictures shown: ${Screen.frames() - before}\n")
            }
            stopReport?.let { log.append("stopped by the player or the app, before that:\n").append(it) }
            PlayState.Ended(
                ProgramRun(last.exitCode, last.milliseconds, log.toString()).judge() is EngineTest.Passed, log.toString(), LogReader.read(last.output),
                exitCode = last.exitCode,
            )
        } catch (e: IOException) {
            PlayState.Ended(false, "$log${e.stackTraceToString()}")
        } finally {
            gameRuns = false
            stopAll()
            chipTimes?.close()
            chipTimes = null
        }
    }

    @Volatile private var chipTimes: ChipTimes? = null

    /**
     * Runs the 32-bit test program with errors for division by zero turned on. If it fails that way,
     * it runs again without them, and programs then also go without.
     */
    private fun check32Bit(log: StringBuilder): ProgramRun {
        val program = context.unpackAsset("engine/wintest.exe", File(home, "wintest.exe"))
        division.writeText("1")
        val run = run(Step("32-bit program", 30, program.path), log)
        if (run.judge() is EngineTest.Passed) return run
        if (stopReport != null) {
            // Ended by the player, which says nothing about the program.
            division.delete()
            return run
        }
        if (run.exitCode == null) stopAll()
        division.writeText("0")
        run(Step("32-bit program without division errors", 30, program.path), log)
        return run
    }

    /** The program lies where games do: at the start of a drive, with a long name. See [closeTranslatorSettings]. */
    private fun check64Bit(log: StringBuilder): ProgramRun {
        val program = context.unpackAsset("engine/wintest64.exe", File(drive, "drive_c/playcrest-64-bit-test.exe"))
        try {
            return run(Step("64-bit program", 30, "C:\\${program.name}"), log)
        } finally {
            program.delete()
        }
    }

    /**
     * FEX in Hangover 11.16 looks for settings named after each program, but it has already given back the memory
     * that holds the name. What is left of the name can point to the settings folder itself. FEX then reads the
     * folder like an empty file and ends the program. A folder that nobody may open means "no settings" to it.
     */
    private fun closeTranslatorSettings() {
        val folder = File(home, ".config/fex-emu/AppConfig")
        folder.mkdirs()
        Os.chmod(folder.path, 0)
    }

    private val available get() = File(programs, "libwinestart.so").exists()

    /**
     * Puts the app's DirectX and controller libraries in the place of Wine's, for 64-bit and for 32-bit programs,
     * and adds the one that plays videos and the one that runs .NET programs.
     */
    private fun addLibraries(log: StringBuilder, onProgress: (PlayState) -> Unit) {
        val version = context.packageManager.getPackageInfo(context.packageName, 0).lastUpdateTime.toString()
        if (libraries.exists() && libraries.readText() == version) {
            // The driver's test may have failed only because the phone was hot or busy just then, so it gets a second one.
            val tests = if (driver.exists()) DriverChoice.read(driver.readText()).takeIf { it.rows == OLDER_DRIVER }?.reading else null
            if (tests != "1") return
            onProgress(PlayState.MakingWindows)
            // If Android closes the app meanwhile, everything is tested again. A driver is never used half tested.
            libraries.delete()
            chooseDriver(log, 2)
            if (stopReport == null) libraries.writeText(version)
            return
        }
        onProgress(PlayState.MakingWindows)
        libraries.delete()
        AddedFiles(File(drive, "drive_c/windows"), File(drive, "playcrest-added")) { name ->
            File(wine, "lib/wine/${if (name.startsWith("system32")) "aarch64" else "i386"}-windows/${name.substringAfter('/')}")
        }.update(
            listOf("x64" to "system32", "x86" to "syswow64").flatMapTo(mutableSetOf()) { (bits, folder) ->
                (context.assets.list("layers/$bits").orEmpty().toList() + GAMEPAD_LIBRARIES.map { "$it.dll" }).map { "$folder/$it" }
            },
        )
        for ((bits, folder, gamepad) in listOf(Triple("x64", "system32", "xinput64.dll"), Triple("x86", "syswow64", "xinput.dll"))) {
            val target = File(drive, "drive_c/windows/$folder")
            for (name in context.assets.list("layers/$bits").orEmpty()) context.unpackAsset("layers/$bits/$name", File(target, name))
            for (name in GAMEPAD_LIBRARIES) context.unpackAsset("engine/$gamepad", File(target, "$name.dll"))
        }
        chooseTranslator(log)
        checkSleepingMemory(log)
        chooseDriver(log)
        // VKD3D-Proton keeps finished shaders here, see environment(). Otherwise it writes into the game's folder.
        File(drive, "drive_c/$SHADER_FOLDER").mkdirs()
        link(File(drive, DOTNET_FOLDER), dotnet)
        val added = listOf("addlibrary64.exe", "addlibrary.exe").all { name ->
            val program = context.unpackAsset("engine/$name", File(home, name))
            listOf(VIDEO_LIBRARY, DOTNET_LIBRARY).all { library ->
                run(Step("$name $library", ADD_SECONDS, program.path, library), log).exitCode == 0
            }
        }
        // Otherwise it is tried again the next time. Many games need neither videos nor .NET.
        if (added) libraries.writeText(version)
    }

    /**
     * FEX has a newer version, which keeps translated code for the next start, and an older one that has run on more phones.
     * The newer one is used wherever it runs a small program, also with the code that it kept from the first time.
     */
    private fun chooseTranslator(log: StringBuilder) {
        needsOlder.delete()
        for (name in listOf(TRANSLATOR, OLDER_TRANSLATOR)) File(wine, "lib/wine/aarch64-windows/$name").copyTo(File(drive, "drive_c/windows/system32/$name"), true)
        if ((1..2).all { check64Bit(log).judge() is EngineTest.Passed } || stopReport != null) return
        needsOlder.writeText("")
        log.append("the newer translator for 64-bit programs does not work here, so the older one is used\n")
        check64Bit(log)
    }

    /**
     * engine/aside.h moves memory that a game does not use into a file. One mistake there would break a game after minutes, so
     * it has to prove itself on every phone first: a program that uses its memory in all ways while everything in it is moved
     * all the time. The test takes some seconds after an update of the app.
     */
    private fun checkSleepingMemory(log: StringBuilder) {
        keepsMemory.delete()
        val moved = listOf("wintest64.exe", "wintest.exe").all { name ->
            val program = context.unpackAsset("engine/$name", File(home, name))
            val run = run(Step("moving memory, $name", 40, program.path, "memory", extra = mapOf(ASIDE to "all")), log)
            SleepingMemory.works(run)
        }
        // What was moved for the test says nothing about the game.
        SleepingMemory.forget()
        if (moved || stopReport != null) return
        keepsMemory.writeText("")
        log.append("moving memory to a file does not work here, so games keep all of theirs\n")
    }

    /**
     * The app has its own graphics driver, engine/turnip.py, which keeps small textures in a sixth of the memory and does some
     * things in another way than the original. What is right for this phone's chip is only known from trying. First, how short
     * the rows of small textures may be: a test compares many textures with ones that are kept the usual way. Then each new way
     * against the old one: they do the same work in turns, and the new one is only used if it is faster and draws the same.
     * After that the driver has to draw with DirectX 11 and 12. If it cannot, it goes on with the old ways, and if that does
     * not help either, the ready-made driver does it, as before. The report of every session then says why.
     */
    private fun chooseDriver(log: StringBuilder, tests: Int = 1) {
        val before = if (driver.exists()) driver.readText() else null
        testDrivers(log, tests)
        // What was found out until then is not enough to use it.
        if (stopReport != null) if (before != null) driver.writeText(before) else driver.delete()
    }

    private fun testDrivers(log: StringBuilder, tests: Int) {
        val program = context.unpackAsset("engine/gfxtest64.exe", File(home, "gfxtest64.exe"))
        fun test(name: String, vararg words: String, extra: Map<String, String> = emptyMap()) =
            run(Step("the app's graphics driver, $name", 40, program.path, *words, graphics = true, debug = GAME_DEBUG, extra = extra, check = true), log)
        val failed = linkedSetOf<String>()
        fun passes(name: String, run: ProgramRun) = (run.judge() is EngineTest.Passed).also { if (!it) failed += DriverChoice.failure(name, run) }
        for (rows in listOf("64", "256")) {
            var choice = DriverChoice(rows, old = DriverChoice.WAYS)
            driver.writeText(choice.write())
            val textures = test("rows of $rows bytes", "textures")
            if (stopReport != null) return
            if (!passes("rows of $rows", textures)) continue
            Regex("time to read small textures=([0-9.]+)").find(textures.output)?.let { choice = choice.copy(reading = it.groupValues[1]) }
            for (tried in DriverChoice.QUESTIONS) {
                val others = choice.old.filterNot { it in tried }
                val output = test("new ways $tried", "pace", tried, extra = mapOf(OLD_WAYS to others, TRY_WAYS to tried)).output
                if (stopReport != null) return
                choice = choice.copy(old = others + DriverChoice.compare(output, tried), measured = "${choice.measured} $tried: ${DriverChoice.summary(output)}".trim())
            }
            // Memory that comes when it is touched. Where that does not work, the game gets all of it at once, as from any other driver.
            val sooner = choice
            choice = choice.copy(old = choice.old.filterNot { it == DriverChoice.LATER })
            driver.writeText(choice.write())
            val later = test("memory that comes when it is used", "later")
            if (stopReport != null) return
            val saved = DriverChoice.saved(later.output)
            choice = if (passes("later", later)) choice.copy(measured = "${choice.measured} $saved") else sooner.copy(measured = "${choice.measured} $saved failed: ${failed.last()}")
            // Textures without their largest sizes. Where that does not work, all of them stay whole.
            val whole = choice
            choice = choice.copy(old = choice.old.filterNot { it == DriverChoice.FEWER })
            driver.writeText(choice.write())
            val fewer = test("textures without their largest sizes", "fewer", extra = mapOf("PLAYCREST_FEWER" to "1", "PLAYCREST_TEXTURES" to "512"))
            if (stopReport != null) return
            val left = DriverChoice.fewer(fewer.output)
            choice = if (passes("fewer", fewer)) choice.copy(measured = "${choice.measured} $left") else whole.copy(measured = "${choice.measured} $left failed: ${failed.last()}")
            for (old in listOf(choice.old, DriverChoice.WAYS).distinct()) {
                choice = choice.copy(old = old)
                driver.writeText(choice.write())
                val works = listOf("11", "12").all { passes("DirectX $it, old ways ${old.ifEmpty { "none" }}", test("old ways ${old.ifEmpty { "none" }}, DirectX $it", it, "2")) }
                // What the tests drew says nothing about the game.
                GraphicsMemory.forget()
                LaterMemory.forget()
                if (works || stopReport != null) return
                choice = choice.copy(measured = "${choice.measured} failed: ${failed.last()}")
            }
        }
        driver.writeText(DriverChoice(OLDER_DRIVER, "$tests", measured = failed.joinToString("; ")).write())
        log.append("the app's own graphics driver does not work here, so the older one is used: $failed\n")
    }

    /** What the driver was found to be good at here, or null for the ready-made one. A [check] is about this one, whatever the game uses. */
    private fun ownDriver(check: Boolean = false): DriverChoice? {
        val older = options.driver == Driver.OLDER || (options.driver == Driver.AUTOMATIC && AutoSetting.OTHER_DRIVER in auto)
        if ((!check && older) || !driver.exists()) return null
        val choice = DriverChoice.read(driver.readText()).takeIf { it.rows != OLDER_DRIVER }
        return if (!check && options.driver == Driver.AUTOMATIC && AutoSetting.KNOWN_WAYS in auto) choice?.copy(old = DriverChoice.WAYS) else choice
    }

    /** What to change when a game crashes with the graphics driver that it has now, or null when there is no other one. */
    val otherDriver: AutoSetting?
        get() = ownDriver()?.let { if (it.hasNewWays) AutoSetting.KNOWN_WAYS else AutoSetting.OTHER_DRIVER }

    /** For the report of a session. */
    val driverName: String
        get() = ownDriver()?.describe() ?: ("older, " + when {
            options.driver == Driver.OLDER -> "chosen by the player"
            options.driver == Driver.AUTOMATIC && AutoSetting.OTHER_DRIVER in auto -> "because the game crashed with the own one"
            !driver.exists() -> "because the own one was not tested"
            else -> "because of a test of the own one: ${DriverChoice.read(driver.readText()).measured.ifEmpty { "?" }}"
        })

    /** Unpacks Wine and makes the Windows folder when needed. Returns the step that failed, or null. */
    private fun prepare(log: StringBuilder, onProgress: (PlayState) -> Unit): ProgramRun? {
        val version = install { onProgress(PlayState.Installing(it)) }
        // Making the folder needs no graphics or sound, and is known to work without them.
        playLibraries.keys.forEach(File::delete)
        if (ready.exists() && ready.readText() == version) return null
        onProgress(PlayState.MakingWindows)
        // Wine now writes its own libraries over them.
        libraries.delete()
        val step = if (ready.exists()) {
            // Keeps what is in the folder, such as saved games.
            Step("update the Windows folder", FIRST_RUN_SECONDS, "wineboot.exe", "--update", dotnet = false)
        } else {
            // Links in it lead to the player's files.
            deleteTree(drive)
            drive.mkdirs()
            File(drive, "user.reg").writeText(SETTINGS)
            Step("create the Windows folder", FIRST_RUN_SECONDS, "wineboot.exe", "--init", dotnet = false)
        }
        val run = run(step, log)
        if (run.exitCode != 0) return run
        ready.writeText(version)
        return null
    }

    /**
     * [debug] adds to what Wine writes in the log. Without [dotnet] Wine does not look for .NET: while it makes the
     * Windows folder it would offer to download it.
     */
    private inner class Step(
        val name: String,
        val timeoutSeconds: Long,
        vararg val command: String,
        val folder: File = home,
        val graphics: Boolean = false,
        val debug: String = "",
        val dotnet: Boolean = true,
        val extra: Map<String, String> = emptyMap(),
        /** One of the app's own checks. It gets the usual options, because what it finds out holds for every game. */
        val check: Boolean = false,
        /** Where its log goes when it has to outlive the app. */
        val kept: KeptLog? = null,
        /** See [ProgramRun.start]. */
        val leaveOut: ((String) -> Boolean)? = null,
        /** Whether to look for what still went on when its time was over, which itself takes some seconds. */
        val explain: Boolean = true,
    )

    private fun run(step: Step, log: StringBuilder, othersRun: () -> Boolean = { false }): ProgramRun {
        home.mkdirs()
        closeTranslatorSettings()
        val run = ProgramRun.start(
            listOf(File(unix, "wine").path) + step.command, step.folder,
            // Wine turns PWD into the program's folder. Without it, links on the way there are lost.
            environment(step.graphics, step.debug, step.dotnet, step.check) + step.extra + ("PWD" to step.folder.path), step.timeoutSeconds,
            newPipe(), step.kept?.also { it.start(log.toString()) }, step.leaveOut, othersRun,
        )
        log.append("== ${step.name}: exit code ${run.exitCode ?: "none, stopped"}, ${run.milliseconds} ms\n")
        log.append(run.output)
        if (run.exitCode == null && step.explain) log.append(describeStop())
        return run
    }

    /** Where a program prints to. See [ProgramRun.start], which also works without it. */
    private fun newPipe(): File? = try {
        File(temp, "output").also {
            it.delete()
            temp.mkdirs()
            Os.mkfifo(it.path, OsConstants.S_IRUSR or OsConstants.S_IWUSR)
        }
    } catch (_: ErrnoException) {
        null
    }

    private fun describePhone() = "Playcrest ${context.packageManager.getPackageInfo(context.packageName, 0).versionName}, " +
        "${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE}, Linux ${System.getProperty("os.version")}, " +
        "page ${Os.sysconf(OsConstants._SC_PAGESIZE)}\n"

    /** What was still going on when a step ran out of time. Call before [stopAll]. */
    private fun describeStop() = buildString {
        for (folder in listOf("system32", "syswow64")) {
            val files = File(drive, "drive_c/windows/$folder").listFiles().orEmpty()
            val age = files.maxOfOrNull { it.lastModified() }?.let { (System.currentTimeMillis() - it) / 1000 }
            append("$folder: ${files.size} files, newest ${age ?: "-"} s ago\n")
        }
        for (process in runningPrograms()) append(process).append('\n')
        if (playLibraries.keys.all(File::exists)) append(readWindows())
    }

    /** The texts in all open windows, because a game may wait for an answer that the player did not see. */
    private fun readWindows(): String {
        val program = context.unpackAsset("engine/wintext.exe", File(home, "wintext.exe"))
        val run = ProgramRun.start(listOf(File(unix, "wine").path, program.path), home, environment(), WINDOWS_SECONDS)
        val windows = run.output.lineSequence().filter { it.startsWith("window:") }.joinToString("") { "$it\n" }
        return windows + if (run.exitCode == 0) "" else "windows not read, exit code ${run.exitCode ?: "none, stopped"}\n"
    }

    /** Ends the program at the player's wish. With [explain], the log then says what was going on. */
    fun stop(explain: Boolean) {
        val first = stopReport == null
        if (first) stopReport = ""
        // Pressed again: the player does not want to wait for the report.
        if (first && explain) {
            stopReport = try {
                describeStop()
            } catch (e: IOException) {
                "$e\n"
            }
        }
        stopAll()
    }

    /** Ends the program because the app wants to start it in another way. */
    fun stopForRestart(why: String) {
        if (stopReport == null) stopReport = "$why\n"
        stopAll()
    }

    @Volatile private var stopReport: String? = null

    /** Ends every Windows program, including helpers that stay in the background. */
    private fun stopAll() {
        if (File(wine, "bin/wineserver").exists()) ProgramRun.start(listOf(File(wine, "bin/wineserver").path, "-k"), home, environment(), 10)
    }

    /** In bytes. */
    private val phoneMemory by lazy {
        ActivityManager.MemoryInfo().also { context.getSystemService(ActivityManager::class.java).getMemoryInfo(it) }.totalMem
    }

    private fun environment(graphics: Boolean = false, debug: String = "", dotnet: Boolean = true, check: Boolean = false) = mapOf(
        "HOME" to home.path,
        "TMPDIR" to temp.path,
        "USER" to "player",
        "LC_ALL" to "en_US.UTF-8",
        "WINEPREFIX" to drive.path,
        "FONTCONFIG_FILE" to File(wine, "fonts.conf").path,
        // Which translators run 32-bit and 64-bit programs.
        "HODLL" to "wowbox64.dll",
        "HODLL64" to if (olderTranslator(graphics && !check)) OLDER_TRANSLATOR else TRANSLATOR,
        // The older one does not know these. The newer one checks every piece of kept code against the program.
        "FEX_DISKCACHE" to if (drive.usableSpace > 2 * KeptCode.ONE) "1" else "0",
        "FEX_DISKCACHEMAXFILESIZE" to "${KeptCode.ONE}",
        // Not what a game writes into memory by itself or changes there: with it, God of War crashed at 4 of 7 starts, and
        // without it at none of 6.
        "FEX_DISKCACHEANONCACHING" to "0",
    ) + keepCode("other") + mapOf(
        // Programs expect an error when they divide by zero; ARM processors just answer 0.
        "BOX64_DYNAREC_DIV0" to if (division.exists()) division.readText() else "0",
        // Read by engine/win32u/screen.c. All programs have to agree on it.
        "ANDROPC_SCREEN_SIZE" to options.screenMode(context, auto).toString(),
        "ANDROPC_SCREEN_SIZES" to if (AutoSetting.FEW_SIZES in auto) "few" else "all",
        // Read by windows_vulkan.cpp and windows_side.cpp.
        "ANDROPC_SCREEN" to screen.path,
        "ANDROPC_LIVE" to live.path,
        "ANDROPC_VULKAN" to if (ownDriver(check) == null) File(wine, "lib/libvulkan_freedreno.so").path else File(programs, "libturnip.so").path,
        "PLAYCREST_SMALL" to ownDriver(check)?.rows.orEmpty(),
        // Joined groups were never tried together with the other way to reach large buffers.
        OLD_WAYS to ownDriver(check)?.old.orEmpty() + if (AutoSetting.LARGE_BUFFERS in auto && !check) "w" else "",
        // Read by our DirectX 12 layer, which asks the driver for such memory. Another driver would not know what is meant.
        "PLAYCREST_LATER" to if (ownDriver(check)?.old?.contains(DriverChoice.LATER) == false && (check || !options.memoryAtOnce)) "1" else "",
        "MESA_SHADER_CACHE_DIR" to preparedShaders(context).path,
        // Mesa keeps nothing on Android unless it is told to. Up to 0.8.8 our own driver forgot all shaders when a game ended.
        // A shader takes about 9 KB, and a large game has 25,000 of them for each of the two drivers.
        "MESA_SHADER_CACHE_DISABLE" to "false",
        "MESA_SHADER_CACHE_MAX_SIZE" to "2G",
        // Games write vertices and values straight into the graphics chip's memory. Without this it is memory that the
        // processor does not cache. Translated programs keep every write in order, and there each one would have to arrive
        // before the next. DXVK avoids that memory by itself only when it draws in tiles, VKD3D-Proton never.
        "tu_override_uncached_as_cache_coherent" to "true",
        // Mesa turns OpenGL into Vulkan. Its own compiler for the processor is left out, see engine/opengl.py.
        "MESA_LOADER_DRIVER_OVERRIDE" to "zink",
        "GALLIUM_DRIVER" to "zink",
        "DRAW_USE_LLVM" to "false",
        "DXVK_LOG_LEVEL" to "info",
        "DXVK_LOG_PATH" to "none",
        "VKD3D_SHADER_CACHE_PATH" to windowsPath(SHADER_FOLDER),
        ASIDE to if (keepsMemory.exists()) "off" else options.movedMemory.way,
        // In MB, read by Wine's core, see engine/quickwait.py.
        "PLAYCREST_PC_MEMORY" to options.toldMemoryWith(phoneMemory, auto)?.toString().orEmpty(),
        "WINEDEBUG" to "err+all,fixme-all,+timestamp,+pid$debug",
        // Web pages, menus and the crash window are not part of the app.
        "WINEDLLOVERRIDES" to "mshtml,winemenubuilder.exe,winedbg.exe=d" + (if (dotnet) "" else ";mscoree=d") +
            if (graphics) layers(if (check) emptySet() else auto, if (check) Layer.AUTOMATIC else options.layer) else "",
        // The player's options are for games. The app's own checks always run the same way.
    ) + when {
        !graphics -> PlayOptions().environment()
        check -> PlayOptions().environment() + ("DXVK_CONFIG_FILE" to graphicsConfig(PlayOptions(), emptySet()))
        else -> gameMemory() + options.environment(auto) + chipTimes?.environment.orEmpty() + ("DXVK_CONFIG_FILE" to graphicsConfig(options, auto))
    } + extraSettings()

    /** Which cores a game uses and how it is kept within the phone's memory. The app's own checks do without both. */
    private fun gameMemory() = options.graphicsMemory(phoneMemory, auto, leavesOut = ownDriver()?.old?.contains(DriverChoice.FEWER) == false) +
        (Cores.mask(options.cores)?.let { mapOf("PLAYCREST_CORES" to it) } ?: emptyMap())

    private fun olderTranslator(game: Boolean) = when (if (game) options.translator else Translator.AUTOMATIC) {
        Translator.NEWER -> false
        Translator.OLDER -> true
        Translator.AUTOMATIC -> needsOlder.exists() || AutoSetting.OTHER_TRANSLATOR in auto
    }

    /** [name] is a folder of [keptCode]. */
    private fun keepCode(name: String) = mapOf("FEX_APP_CACHE_LOCATION" to windowsPath("$CODE_FOLDER/$name") + "\\")

    /** [path] is on drive C. */
    private fun windowsPath(path: String) = "C:\\" + path.replace('/', '\\')

    /** Writes the options of the DirectX layers down, and returns where programs find them. */
    private fun graphicsConfig(options: PlayOptions, auto: Set<AutoSetting>): String {
        val lines = options.graphicsConfig(phoneMemory, Runtime.getRuntime().availableProcessors(), auto)
        File(drive, "drive_c/$GRAPHICS_CONFIG").writeText(lines.joinToString("\n", postfix = "\n"))
        return windowsPath(GRAPHICS_CONFIG)
    }

    /** Which libraries for graphics and controllers are the app's own ones, and which are Wine's. */
    private fun layers(auto: Set<AutoSetting>, chosen: Layer): String {
        val opengl = chosen == Layer.OPENGL || (chosen == Layer.AUTOMATIC && AutoSetting.OTHER_LAYER in auto)
        val (own, wines) = DIRECTX_LIBRARIES.partition { !opengl || it.startsWith("d3d12") }
        return (own + GAMEPAD_LIBRARIES).joinToString(",", ";", "=n") + if (wines.isEmpty()) "" else wines.joinToString(",", ";", "=b")
    }

    /**
     * For finding faults: lines like WINEDEBUG=+seh in this file are added to, or replace, the ones above. Some of them slow
     * a game down or fill the phone, so a file that was forgotten there goes after an hour, with what it left behind.
     */
    private fun extraSettings(): Map<String, String> {
        val file = File(home, "settings.txt")
        if (!file.exists()) return emptyMap()
        if (System.currentTimeMillis() - file.lastModified() > 3_600_000) {
            listOf(file.name, "trace.csv", "tu.txt").forEach { File(home, it).delete() }
            return emptyMap()
        }
        return file.readLines().filter { '=' in it }.associate { it.substringBefore('=').trim() to it.substringAfter('=').trim() }
    }

    /** Returns the version of Wine. */
    @Throws(IOException::class)
    private fun install(onPercent: (Int) -> Unit): String {
        val (version, files, parts) = context.assets.open("wine/version").use { it.reader().readText() }.trim().split(' ')
        val done = File(wine, "version")
        if (!done.exists() || done.readText() != version) {
            onPercent(0)
            wine.deleteRecursively()
            unpack(parts.toInt(), files.toInt(), onPercent)
            done.writeText(version)
        }
        for (part in ADDED_PARTS) {
            val partVersion = context.assets.open("wine/$part.txt").use { it.reader().readText() }
            val donePart = File(wine, part)
            if (donePart.exists() && donePart.readText() == partVersion) continue
            onPercent(100)
            donePart.delete()
            context.assets.open("wine/$part.tar.xz").use { TarReader.unpack(XZInputStream(it), wine) }
            if (part == DOTNET) File(dotnet, "links").forEachLine { line ->
                val (name, target) = line.split('\t')
                link(File(dotnet, name), File(dotnet, target))
            }
            donePart.writeText(partVersion)
        }
        // Android starts programs only from the app's own library folder, which moves on every update.
        link(File(unix, "wine"), File(programs, "libwinestart.so"))
        link(File(wine, "bin/wineserver"), File(programs, "libwineserver.so"))
        // Belongs to that wineserver, see engine/quickwait.h. Wine finds its folder through this file, so no link.
        File(programs, "libwinentdll.so").copyTo(File(unix, "ntdll.so"), overwrite = true)
        return version
    }

    private fun unpack(parts: Int, files: Int, onPercent: (Int) -> Unit) {
        val count = AtomicInteger()
        val pool = Executors.newFixedThreadPool(minOf(parts, Runtime.getRuntime().availableProcessors()))
        try {
            val jobs = (0 until parts).map { part ->
                pool.submit(Callable {
                    context.assets.open("wine/part$part.tar.xz").use { file ->
                        TarReader.unpack(XZInputStream(file), wine) {
                            val now = count.incrementAndGet()
                            if (now * 100 / files != (now - 1) * 100 / files) onPercent(now * 100 / files)
                        }
                    }
                })
            }
            jobs.forEach { it.get() }
        } catch (e: ExecutionException) {
            throw IOException("could not unpack Wine", e.cause)
        } finally {
            pool.shutdownNow()
        }
    }

    private fun link(link: File, target: File) {
        link.parentFile?.mkdirs()
        link.delete()
        try {
            Os.symlink(target.path, link.path)
        } catch (e: ErrnoException) {
            throw IOException("could not link $link", e)
        }
    }

    companion object {
        /** Read by engine/aside.h. */
        private const val ASIDE = "PLAYCREST_ASIDE"

        /** Read by the app's graphics driver, see engine/turnip.py: the ways of [DriverChoice.old], and those that are being compared. */
        private const val OLD_WAYS = "PLAYCREST_OLD"
        private const val TRY_WAYS = "PLAYCREST_TRY"
        private const val PHONES_DRIVER = "/system/lib64/libvulkan.so"

        /** In place of a length of rows in [driver]. */
        private const val OLDER_DRIVER = "older"

        fun driveC(context: Context) = File(context.filesDir, "windows/drive_c")

        /** What FEX has translated of 64-bit programs. */
        fun keptCode(context: Context) = File(driveC(context), CODE_FOLDER)

        /** What DXVK has translated of games' shaders, and which of them the graphics driver has ready. The two belong together. */
        fun keptShaders(context: Context) = File(driveC(context), "users/player/AppData/Local/dxvk")

        /** All programs share one Windows folder and end together. */
        private val oneAtATime = Any()

        // The first run also builds the Windows folder, which copies hundreds of files.
        private const val FIRST_RUN_SECONDS = 120L

        private const val DAY_SECONDS = 86_400L

        private const val WINDOWS_SECONDS = 8L

        /** After this no more runs of [measurePhonesDriver] begin, because a visit has only three minutes for everything. */
        private const val PHONES_DRIVER_SECONDS = 50

        /** For one installer that came with a game. */
        private const val REDISTRIBUTABLE_SECONDS = 180L

        /** The program gives each need 25 seconds at most, and nearly all end much sooner. */
        private const val NEEDS_SECONDS = 240L

        /** Also logs which libraries a game loads, and the messages it shows or writes for its makers. */
        private const val GAME_DEBUG = ",+loaddll,+msgbox,+debugstr"

        /** Of win32u's sysparams.c and d3dkmt.c. Some games ask them all the time, so this is not always on. */
        private const val GRAPHICS_DEBUG = ",+system,+d3dkmt"
        private val GRAPHICS_NOTES = listOf(":trace:system:", ":trace:d3dkmt:")

        /** The Windows drive that holds the game's folder. */
        private const val GAME_DRIVE = "g:"

        /** Short and in plain letters, whatever the real name is: old games understand nothing else. */
        private const val GAME_FOLDER = "Game"

        /** Parts that come on top of Wine: assets/wine/NAME.tar.xz with the version in NAME.txt. See engine/added.py. */
        private const val DOTNET = "dotnet"
        private val ADDED_PARTS = listOf("added", DOTNET)

        /** Where Wine looks for [DOTNET] first, in the Windows folder. */
        private const val DOTNET_FOLDER = "drive_c/windows/mono/mono-2.0"

        private const val DOTNET_LIBRARY = "mscoree.dll"

        /** Adding .NET installs a small package, which takes the longest. */
        private const val ADD_SECONDS = 90L

        /** Also in assets/layers, see engine/video.py. */
        private const val VIDEO_LIBRARY = "winegstreamer.dll"

        /** It needs about a quarter of that. */
        private const val SPEED_SECONDS = 90L

        /** The DirectX files in assets/layers, see engine/wine.py. */
        private val DIRECTX_LIBRARIES = listOf("d3d8", "d3d9", "d3d10core", "d3d11", "d3d12", "d3d12core", "dxgi")

        /** On drive C. */
        private const val SHADER_FOLDER = "windows/playcrest-shaders"
        private const val CODE_FOLDER = "windows/playcrest-code"

        /** See engine/fex.py. */
        private const val TRANSLATOR = "libarm64ecfex.dll"
        private const val OLDER_TRANSLATOR = "libarmfex2608.dll"

        /** On drive C. */
        private const val GRAPHICS_CONFIG = "windows/playcrest-dxvk.conf"

        /** The names under which games know the library for Xbox controllers. */
        private val GAMEPAD_LIBRARIES = listOf("xinput1_1", "xinput1_2", "xinput1_3", "xinput1_4", "xinput9_1_0")

        // Wine has no driver for our screen. Without one it leaves windows, OpenGL and the mouse to win32u.so,
        // where engine/win32u.py connects them with the app. Do not set a virtual desktop: Wine 11.16 then
        // finds no screen at all.
        private val SETTINGS = """
            WINE REGISTRY Version 2

            [Software\\Wine\\Drivers]
            "Graphics"="null"

        """.trimIndent()
    }
}

/** What the player sees while a Windows program starts, runs and ends. */
sealed interface PlayState {
    data class Installing(val percent: Int) : PlayState

    data object MakingWindows : PlayState

    /** Other apps are packed or closed first, see [com.andropc.app.play.RoomService]. */
    data object MakingRoom : PlayState

    /** Runs an installer that came with the game. */
    data class Adding(val part: Redistributable) : PlayState

    data object Starting : PlayState

    /** The game ended too early, and starts again in another way. */
    data object Retrying : PlayState

    /** Takes some seconds, because the log then says what the program was doing. */
    data object Stopping : PlayState

    /** [passed] is only true for the app's own test programs. */
    data class Ended(
        val passed: Boolean, val log: String, val findings: LogFindings? = null, val retried: Boolean = false,
        /** Null if the program was stopped, or never started. */
        val exitCode: Int? = null,
        /** Null unless a setup program ran. */
        val installed: List<Installed>? = null,
    ) : PlayState
}
