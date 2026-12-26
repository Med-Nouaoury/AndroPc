package com.andropc.app.engine

import android.content.Context
import android.os.Build
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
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

    /** Present once a Windows program has run in [drive]; until then a failed start is thrown away. */
    private val ready = File(drive, "andropc-ready")
    private val home = File(context.filesDir, "home")
    private val unix = File(wine, "lib/wine/aarch64-unix")
    private val programs = File(context.applicationInfo.nativeLibraryDir)

    /** Runs a small 32-bit Windows program that checks its own results. Blocks for up to minutes the first time. */
    fun selfTest(onProgress: (EngineTest) -> Unit): EngineTest {
        if (!File(programs, "libwinestart.so").exists()) return EngineTest.NotOnThisCpu
        try {
            install { onProgress(EngineTest.Installing(it)) }
            onProgress(EngineTest.Running)
            val program = context.unpackAsset("engine/wintest.exe", File(home, "wintest.exe"))
            try {
                // Separate steps, so that the log shows how far a phone gets.
                val steps = buildList {
                    if (!ready.exists()) {
                        drive.deleteRecursively()
                        drive.mkdirs()
                        // Nothing shows Wine's windows yet; without this it refuses to create any.
                        File(drive, "user.reg").writeText(NO_SCREEN)
                        add(Step("create the Windows folder", FIRST_RUN_SECONDS, "wineboot.exe", "--init"))
                        add(Step("64-bit program", 60, "cmd.exe", "/c", "ver"))
                    }
                    add(Step("32-bit program", 60, program.path, debug = ",+seh"))
                }
                val log = StringBuilder(describePhone())
                for (step in steps) {
                    val run = run(step)
                    log.append("== ${step.name}: exit code ${run.exitCode ?: "none, stopped"}, ${run.milliseconds} ms\n")
                    log.append(run.output)
                    if (run.exitCode == null) log.append(describeStop())
                    val last = step === steps.last()
                    val result = ProgramRun(run.exitCode, run.milliseconds, log.toString()).judge()
                    if (last && result is EngineTest.Passed) ready.writeText("")
                    if (last || run.exitCode != 0) return result
                }
                error("the last step always returns")
            } finally {
                stopAll()
            }
        } catch (e: IOException) {
            return EngineTest.Failed(e.stackTraceToString())
        }
    }

    /** [debug] adds to what Wine writes in the log. */
    private class Step(val name: String, val timeoutSeconds: Long, vararg val command: String, val debug: String = "")

    private fun run(step: Step): ProgramRun {
        home.mkdirs()
        drive.mkdirs()
        return ProgramRun.start(listOf(File(unix, "wine").path) + step.command, home, environment(step.debug), step.timeoutSeconds)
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
    private fun stopAll() {
        ProgramRun.start(listOf(File(wine, "bin/wineserver").path, "-k"), home, environment(), 10)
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
        "WINEDEBUG" to "err+all,fixme-all,+timestamp,+pid$debug",
        // .NET, web pages, menus and the crash window are not part of the app.
        "WINEDLLOVERRIDES" to "mscoree,mshtml,winemenubuilder.exe,winedbg.exe=d",
    )

    @Throws(IOException::class)
    private fun install(onPercent: (Int) -> Unit) {
        val (version, files, parts) = context.assets.open("wine/version").use { it.reader().readText() }.trim().split(' ')
        val done = File(wine, "version")
        if (!done.exists() || done.readText() != version) {
            onPercent(0)
            wine.deleteRecursively()
            unpack(parts.toInt(), files.toInt(), onPercent)
            done.writeText(version)
        }
        // Android starts programs only from the app's own library folder, which moves on every update.
        link(File(unix, "wine"), "libwinestart.so")
        link(File(wine, "bin/wineserver"), "libwineserver.so")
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

    private fun link(link: File, program: String) {
        link.parentFile?.mkdirs()
        link.delete()
        try {
            Os.symlink(File(programs, program).path, link.path)
        } catch (e: ErrnoException) {
            throw IOException("could not link $program", e)
        }
    }

    private companion object {
        // The first run also builds the Windows folder, which copies hundreds of files.
        const val FIRST_RUN_SECONDS = 300L

        val NO_SCREEN = """
            WINE REGISTRY Version 2

            [Software\\Wine\\Drivers]
            "Graphics"="null"

        """.trimIndent()
    }
}
