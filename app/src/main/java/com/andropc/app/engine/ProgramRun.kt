package com.andropc.app.engine

import com.andropc.app.play.ChipStops
import com.andropc.app.play.Complaints
import com.andropc.app.play.GameMessage
import com.andropc.app.play.GraphicsMemory
import com.andropc.app.play.LargestMemory
import com.andropc.app.play.PlacedMemory
import com.andropc.app.play.LargeBuffers
import com.andropc.app.play.LaterMemory
import com.andropc.app.play.SleepingMemory
import com.andropc.app.play.ToldMemory
import com.andropc.app.play.UploadMemory
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.io.RandomAccessFile
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/** Keeps the start and the end of what a program prints; a program that hangs says why at the end. */
class ProgramLog(private val half: Int = 32 * 1024) {
    private val start = StringBuilder()
    private val end = ArrayDeque<String>()
    private var endLength = 0
    private var skipped = 0

    @Synchronized
    fun add(line: String) {
        if (isNoise(line)) return
        if (end.isEmpty() && start.length + line.length < half) {
            start.append(line).append('\n')
            return
        }
        end.addLast(line)
        endLength += line.length + 1
        while (endLength > half && end.size > 1) {
            endLength -= end.removeFirst().length + 1
            skipped++
        }
    }

    @Synchronized
    override fun toString() = buildString {
        append(start)
        if (skipped > 0) append("... $skipped lines left out ...\n")
        end.forEach { append(it).append('\n') }
    }

    companion object {
        private val OWN_LIBRARY = Regex(""":loaddll:.* at [0-9A-Fa-f]{16}: builtin""")

        /** Wine loaded one of its own 64-bit libraries. There are hundreds, and they say little about a game. */
        fun isNoise(line: String) = line.contains(":loaddll:") && line.contains(OWN_LIBRARY)
    }
}

/** The app's own processes: name, state (R = busy, S = waiting) and processor time used. */
fun runningPrograms(): List<String> = programs { process, state, work ->
    val name = File(process, "cmdline").readText().replace('\u0000', ' ').trim()
    "running: ${process.name} $name, state $state, ${work.seconds} s"
}

/** What programs have used so far: processor time, and how often they stood still until Android had fetched back a piece of memory. */
data class Work(val seconds: Double, val fetched: Long, val read: Long = 0, val stored: Long = 0) {
    operator fun plus(other: Work) = Work(seconds + other.seconds, fetched + other.fetched, read + other.read, stored + other.stored)
}

/**
 * How long the threads of a game had work and waited for a processor core, in seconds, all of them together. When Android closes
 * and starts its own programs again and again, because memory is short, they take the cores, and no other number shows it.
 */
fun waitsForCores(): Double = programs { process, _, _ ->
    File(process, "task").listFiles().orEmpty().sumOf { thread ->
        try {
            waitIn(File(thread, "schedstat").readText())
        } catch (_: IOException) {
            0L // It ended meanwhile.
        }
    }
}.sum() / 1e9

/** From a thread's "schedstat": how long it ran, how long it waited, both in nanoseconds, and how often. */
internal fun waitIn(schedstat: String): Long = schedstat.trim().split(' ').getOrNull(1)?.toLongOrNull() ?: 0

/** That of all processes in [runningPrograms] together. */
fun workOfPrograms(): Work = programs { process, _, work -> readBy(process).let { work.copy(read = readIn(it), stored = readIn(it, "read_bytes")) } }.fold(Work(0.0, 0), Work::plus)

/** What a [process] has read and written, or nothing when the phone does not tell. */
private fun readBy(process: File): String = try {
    File(process, "io").readText()
} catch (_: IOException) {
    ""
}

/**
 * From a process' "io". "rchar" counts what programs ask for, wherever Android takes it from. "read_bytes" is what really came
 * from the storage, also for memory that lies in a file, and that is what a game has to wait for.
 */
internal fun readIn(io: String, name: String = "rchar"): Long = io.lineSequence().firstOrNull { it.startsWith("$name:") }?.substringAfter(':')?.trim()?.toLongOrNull() ?: 0

/** The game's own memory in MB, wherever Android keeps it now. What the graphics chip uses is not in it. */
fun memoryOfPrograms(): Int = (programs { process, _, _ -> ownMemoryIn(File(process, "status").readText()) }.sum() / 1024).toInt()

/** In kB, from a process' "status". */
internal fun ownMemoryIn(status: String): Long = status.lineSequence().filter { it.startsWith("RssAnon:") || it.startsWith("VmSwap:") }
    .sumOf { it.substringAfter(':').trim().substringBefore(' ').toLongOrNull() ?: 0 }

private fun <T> programs(read: (File, String, Work) -> T): List<T> = File("/proc").listFiles().orEmpty()
    .filter { it.name.all(Char::isDigit) && it.name != android.os.Process.myPid().toString() }
    .mapNotNull { process ->
        try {
            val stat = File(process, "stat").readText()
            read(process, stat.substringAfterLast(')').trim().substringBefore(' '), workIn(stat))
        } catch (_: IOException) {
            null // It ended meanwhile, or belongs to another app.
        }
    }

/** Reads a process' "stat". After its name in brackets the 10th value counts the waits, the 12th and 13th are user and system time. */
internal fun workIn(stat: String): Work {
    val values = stat.substringAfterLast(')').trim().split(' ')
    return Work((values[11].toLong() + values[12].toLong()) / 100.0, values[9].toLong())
}

private val windowsHelpers = setOf(
    "services", "svchost", "winedevice", "plugplay", "rpcss", "explorer", "conhost", "tabtip", "wineboot",
)

/**
 * Whether a line of [runningPrograms] is a program of the player and not a part of Windows that stays
 * in the background. A program that another one started can appear without its folder.
 */
internal fun isPlayersProgram(line: String): Boolean {
    val end = line.indexOf(".exe", ignoreCase = true)
    if (end < 0) return false
    return line.substring(0, end).substringAfterLast(' ').substringAfterLast('\\').lowercase() !in windowsHelpers
}

/** How a program ended. [exitCode] is null when it had to be stopped. */
class ProgramRun(val exitCode: Int?, val milliseconds: Long, val output: String) {
    /** The test programs exit with 0 and print result=ok only when all their checks pass. */
    fun judge(): EngineTest {
        val passed = exitCode == 0 && output.lineSequence().any { it.trim() == "result=ok" }
        if (passed) return EngineTest.Passed(milliseconds, output)
        val end = if (exitCode == null) "stopped after $milliseconds ms" else "exit code $exitCode"
        return EngineTest.Failed(output + end)
    }

    companion object {

        /**
         * Runs a program and collects what it prints. Blocks until it ends, and then for as long as
         * [othersRun] is true: some programs only start another one, which prints to the same place.
         *
         * On Android, Java stops listening as soon as the first program ends, and what the other one prints is
         * lost. [pipe] avoids that: a named pipe that this function reads by itself.
         *
         * [kept] gets every line at once. Those that [leaveOut] is true for go nowhere.
         */
        @Throws(IOException::class)
        fun start(
            command: List<String>,
            folder: File,
            environment: Map<String, String>,
            timeoutSeconds: Long,
            pipe: File? = null,
            kept: KeptLog? = null,
            leaveOut: ((String) -> Boolean)? = null,
            othersRun: () -> Boolean = { false },
        ): ProgramRun {
            val builder = ProcessBuilder(command).directory(folder).redirectErrorStream(true)
            builder.environment().putAll(environment)
            if (pipe != null) builder.redirectOutput(pipe)
            // While this is open, opening the pipe never waits, and reading it does not end between two programs.
            val keeper = pipe?.let { RandomAccessFile(it, "rw") }
            val start = System.nanoTime()
            val (process, printed) = try {
                val printed = pipe?.let(::FileInputStream)
                val process = builder.start()
                process to (printed ?: process.inputStream)
            } catch (e: IOException) {
                keeper?.close()
                throw e
            }
            process.outputStream.close()
            val output = ProgramLog()
            // Set only while looking for a fault: everything the program prints, without leaving lines out.
            val whole = environment["WHOLE_LOG"]?.let { FileOutputStream(it, true).bufferedWriter() }
            val reader = thread {
                try {
                    printed.bufferedReader().forEachLine {
                        if (leaveOut?.invoke(it) == true) return@forEachLine
                        output.add(it)
                        GraphicsMemory.read(it)
                        PlacedMemory.read(it)
                        LargestMemory.read(it)
                        UploadMemory.read(it)
                        ToldMemory.read(it)
                        SleepingMemory.read(it)
                        LaterMemory.read(it)
                        LargeBuffers.read(it)
                        Complaints.read(it)
                        GameMessage.read(it)
                        ChipStops.read(it)
                        kept?.add(it)
                        whole?.appendLine(it)
                    }
                } catch (_: IOException) {
                    // The stream closes when the process is killed.
                } finally {
                    whole?.close()
                }
            }
            val finished = process.waitFor(timeoutSeconds, TimeUnit.SECONDS)
            if (finished) while (othersRun()) Thread.sleep(1_000) else process.destroyForcibly()
            val milliseconds = (System.nanoTime() - start) / 1_000_000
            keeper?.close()
            // Helpers the program left running may keep the stream open, so do not wait for its end.
            reader.join(1_000)
            return ProgramRun(if (finished) process.exitValue() else null, milliseconds, output.toString())
        }
    }
}
