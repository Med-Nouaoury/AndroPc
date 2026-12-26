package com.andropc.app.engine

import android.content.Context
import java.io.File
import java.io.IOException

sealed interface EngineTest {
    data object Running : EngineTest

    /** Unpacking the files the test needs, which happens once. */
    data class Installing(val percent: Int) : EngineTest

    /** The engine is only built for ARM64. */
    data object NotOnThisCpu : EngineTest

    data class Passed(val milliseconds: Long, val log: String) : EngineTest

    data class Failed(val log: String) : EngineTest

    val inProgress get() = this is Running || this is Installing
}

/** Runs PC programs through Box64, which ships in the app's library folder as libbox64.so. */
class Engine(private val context: Context) {
    private val box64 = File(context.applicationInfo.nativeLibraryDir, "libbox64.so")

    /** Runs a small x86_64 program that checks its own results. Blocks; call it off the main thread. */
    fun selfTest(): EngineTest {
        if (!box64.exists()) return EngineTest.NotOnThisCpu
        return try {
            val folder = File(context.filesDir, "engine")
            val program = context.unpackAsset("engine/selftest", File(folder, "selftest"))
            // Box64 refuses files without this mark, although it reads them instead of starting them.
            if (!program.setExecutable(true)) throw IOException("cannot mark ${program.name} as a program")
            val environment = mapOf("HOME" to folder.path, "TMPDIR" to context.cacheDir.path)
            ProgramRun.start(listOf(box64.path, program.path), folder, environment, 30).judge()
        } catch (e: IOException) {
            EngineTest.Failed(e.toString())
        }
    }
}

internal fun Context.unpackAsset(name: String, target: File): File {
    target.parentFile?.mkdirs()
    assets.open(name).use { input -> target.outputStream().use(input::copyTo) }
    return target
}
