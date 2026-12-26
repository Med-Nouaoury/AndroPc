package com.andropc.app.engine

import android.content.Context
import android.os.Build
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import com.andropc.app.play.Screen
import org.tukaani.xz.XZInputStream
import java.io.File
import java.io.IOException
import java.util.concurrent.Callable
import java.util.concurrent.ExecutionException
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicInteger

/** Runs Windows programs through Wine. Its 32-bit parts translate the processor with Box64. */
class Windows(private val context: Context) {
    // Wine's files name these two folders, see PATHS in engine/wine.py.
    private val wine = File(context.filesDir, "wine")
    private val temp = context.cacheDir

    private val drive = File(context.filesDir, "windows")

    /** Holds the version of Wine that made [drive]. Without it a half-made folder is thrown away. */
    private val ready = File(drive, "andropc-ready")
    private val home = File(context.filesDir, "home")
    private val unix = File(wine, "lib/wine/aarch64-unix")
    private val programs = File(context.applicationInfo.nativeLibraryDir)
    private val screen = File(temp, "screen")

    /** Runs a small 32-bit Windows program that checks its own results. Blocks for up to minutes the first time. */
    fun selfTest(onProgress: (EngineTest) -> Unit): EngineTest = synchronized(oneAtATime) {
        if (!available) return@synchronized EngineTest.NotOnThisCpu
        val log = StringBuilder(describePhone())
        try {
            val failed = prepare(log) { onProgress(if (it is PlayState.Installing) EngineTest.Installing(it.percent) else EngineTest.Running) }
                ?: run(Step("64-bit program", 60, "cmd.exe", "/c", "ver"), log).takeIf { it.exitCode != 0 }
            val program = context.unpackAsset("engine/wintest.exe", File(home, "wintest.exe"))
            val last = failed ?: run(Step("32-bit program", 60, program.path), log)
            ProgramRun(last.exitCode, last.milliseconds, log.toString()).judge()
        } catch (e: IOException) {
            EngineTest.Failed("$log${e.stackTraceToString()}")
        } finally {
            stopAll()
        }
    }

    /** Runs a small program that draws with DirectX 9 and checks its own picture. */
    fun graphicsTest(onProgress: (PlayState) -> Unit) = play(onProgress) { log ->
        val program = context.unpackAsset("engine/gfxtest.exe", File(home, "gfxtest.exe"))
        run(Step("DirectX 9 program", 120, program.path), log)
    }

    /** Runs a game until it ends or [stopAll] is called. [program] is inside [folder], with / between the names. */
    fun play(folder: File, program: String, onProgress: (PlayState) -> Unit) = play(onProgress) { log ->
        link(File(drive, "dosdevices/$GAME_DRIVE"), folder)
        val path = "$GAME_DRIVE\\${program.replace('/', '\\')}"
        val file = File(folder, program)
        log.append("$file, ${file.length()} bytes\n")
        run(Step("game", DAY_SECONDS, path, folder = file.parentFile!!, debug = ",+loaddll"), log).also {
            // Some games start through a small program that hands over to the real one.
            while (runningPrograms().any { it.contains("$GAME_DRIVE\\", ignoreCase = true) }) Thread.sleep(1_000)
        }
    }

    private fun play(onProgress: (PlayState) -> Unit, program: (StringBuilder) -> ProgramRun): PlayState.Ended = synchronized(oneAtATime) {
        val log = StringBuilder(describePhone())
        if (!available) return@synchronized PlayState.Ended(false, "${log}the engine needs an ARM64 processor")
        try {
            if (!Screen.listen(screen.path)) throw IOException("the screen could not start")
            var last = prepare(log, onProgress)
            if (last == null) {
                File(wine, "dxvk/d3d9.dll").copyTo(File(drive, "drive_c/windows/syswow64/d3d9.dll"), overwrite = true)
                onProgress(PlayState.Starting)
                val before = Screen.frames()
                last = program(log)
                log.append("pictures shown: ${Screen.frames() - before}\n")
            }
            PlayState.Ended(ProgramRun(last.exitCode, last.milliseconds, log.toString()).judge() is EngineTest.Passed, log.toString())
        } catch (e: IOException) {
            PlayState.Ended(false, "$log${e.stackTraceToString()}")
        } finally {
            stopAll()
        }
    }

    private val available get() = File(programs, "libwinestart.so").exists()

    /** Unpacks Wine and makes the Windows folder when needed. Returns the step that failed, or null. */
    private fun prepare(log: StringBuilder, onProgress: (PlayState) -> Unit): ProgramRun? {
        val version = install { onProgress(PlayState.Installing(it)) }
        if (ready.exists() && ready.readText() == version) return null
        onProgress(PlayState.MakingWindows)
        val step = if (ready.exists()) {
            // Keeps what is in the folder, such as saved games.
            Step("update the Windows folder", FIRST_RUN_SECONDS, "wineboot.exe", "--update")
        } else {
            drive.deleteRecursively()
            drive.mkdirs()
            File(drive, "user.reg").writeText(SETTINGS)
            Step("create the Windows folder", FIRST_RUN_SECONDS, "wineboot.exe", "--init")
        }
        val run = run(step, log)
        if (run.exitCode != 0) return run
        ready.writeText(version)
        return null
    }

    /** [debug] adds to what Wine writes in the log. */
    private inner class Step(
        val name: String,
        val timeoutSeconds: Long,
        vararg val command: String,
        val folder: File = home,
        val debug: String = "",
    )

    private fun run(step: Step, log: StringBuilder): ProgramRun {
        home.mkdirs()
        val run = ProgramRun.start(
            listOf(File(unix, "wine").path) + step.command, step.folder, environment(step.debug), step.timeoutSeconds,
        )
        log.append("== ${step.name}: exit code ${run.exitCode ?: "none, stopped"}, ${run.milliseconds} ms\n")
        log.append(run.output)
        if (run.exitCode == null) log.append(describeStop())
        return run
    }

    private fun describePhone() = "AndroPC ${context.packageManager.getPackageInfo(context.packageName, 0).versionName}, " +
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
    }

    /** Ends every Windows program, including helpers that stay in the background. */
    fun stopAll() {
        if (File(wine, "bin/wineserver").exists()) ProgramRun.start(listOf(File(wine, "bin/wineserver").path, "-k"), home, environment(), 10)
    }

    private fun environment(debug: String = "") = mapOf(
        "HOME" to home.path,
        "TMPDIR" to temp.path,
        "USER" to "player",
        "LC_ALL" to "en_US.UTF-8",
        "WINEPREFIX" to drive.path,
        "FONTCONFIG_FILE" to File(wine, "fonts.conf").path,
        // Which translator runs 32-bit programs.
        "HODLL" to "wowbox64.dll",
        // Programs expect an error when they divide by zero; ARM processors just answer 0.
        "BOX64_DYNAREC_DIV0" to "1",
        // Read by windows_vulkan.cpp.
        "ANDROPC_SCREEN" to screen.path,
        "ANDROPC_VULKAN" to File(wine, "lib/libvulkan_freedreno.so").path,
        "MESA_SHADER_CACHE_DIR" to File(temp, "shaders").path,
        "DXVK_LOG_LEVEL" to "info",
        "DXVK_LOG_PATH" to "none",
        "WINEDEBUG" to "err+all,fixme-all,+timestamp,+pid$debug",
        // .NET, web pages, menus and the crash window are not part of the app.
        "WINEDLLOVERRIDES" to "mscoree,mshtml,winemenubuilder.exe,winedbg.exe=d;d3d9=n",
    )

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
        // Android starts programs only from the app's own library folder, which moves on every update.
        link(File(unix, "wine"), File(programs, "libwinestart.so"))
        link(File(wine, "bin/wineserver"), File(programs, "libwineserver.so"))
        link(File(wine, "lib/libvulkan.so.1"), File(programs, "libwindowsvulkan.so"))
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

    private companion object {
        /** All programs share one Windows folder and end together. */
        val oneAtATime = Any()

        // The first run also builds the Windows folder, which copies hundreds of files.
        const val FIRST_RUN_SECONDS = 300L

        const val DAY_SECONDS = 86_400L

        /** The Windows drive that holds the game's folder. */
        const val GAME_DRIVE = "g:"

        // Wine does not draw windows itself, only what games draw with Vulkan reaches the screen.
        // The desktop's size is what games find as the screen's size.
        val SETTINGS = """
            WINE REGISTRY Version 2

            [Software\\Wine\\Drivers]
            "Graphics"="null"

            [Software\\Wine\\Explorer]
            "Desktop"="AndroPC"

            [Software\\Wine\\Explorer\\Desktops]
            "AndroPC"="1280x720"

        """.trimIndent()
    }
}

/** What the player sees while a Windows program starts, runs and ends. */
sealed interface PlayState {
    data class Installing(val percent: Int) : PlayState

    data object MakingWindows : PlayState

    data object Starting : PlayState

    /** [passed] is only true for the app's own test programs. */
    data class Ended(val passed: Boolean, val log: String) : PlayState
}
