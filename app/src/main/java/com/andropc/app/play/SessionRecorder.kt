package com.andropc.app.play

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.util.Log
import com.andropc.app.engine.EngineTest
import com.andropc.app.engine.ProgramRun
import com.andropc.app.engine.memoryOfPrograms
import java.io.File
import java.io.IOException

/** What a part of the engine last said about the memory of the running game, in MB. Its lines in the game's log have a [mark]. */
open class MemoryNotes(private val mark: String) {
    @Volatile
    var said: String? = null
        private set

    /** Looks at a [line] of the game's log. */
    fun read(line: String) {
        if (line.contains(mark)) said = line.substringAfter(mark)
    }

    fun forget() {
        said = null
    }
}

/** Our DirectX layers: what the graphics memory is taken for. */
object GraphicsMemory : MemoryNotes("Playcrest memory:")

/** Our DirectX 12 layer: what lies in the graphics memory, textures by their longer side. */
object PlacedMemory : MemoryNotes("Playcrest placed:")

/** The same layer: the largest groups of textures and buffers that are alike, with what was asked for and how many were used. */
object LargestMemory : MemoryNotes("Playcrest groups:")

/** The same layer: how the game uses its large buffers, those that the graphics chip copies from and those for the chip alone. */
object UploadMemory : MemoryNotes("Playcrest upload:")

/** The same layers: how much graphics memory the game was last told it may use, and how much it takes. */
object ToldMemory : MemoryNotes("Playcrest budget:")

/** engine/later.h: how much of the memory that a game has only asked for it really got, because it used it. */
object LaterMemory : MemoryNotes("Playcrest later:")

/** engine/aside.h: how much of what the game does not use has gone from memory into a file. */
object SleepingMemory : MemoryNotes("Playcrest aside:") {
    /** Whether a test program found all of its memory in order, and some of it really was moved meanwhile. */
    fun works(run: ProgramRun) = run.judge() is EngineTest.Passed &&
        run.output.lineSequence().any { line -> MOVED.find(line)?.let { it.groupValues[1].toInt() > 0 } == true }

    private val MOVED = Regex("Playcrest aside: moved (\\d+)")
}

/**
 * Writes down what the phone did in every second of play, in files that stay on the phone. So speed, heat and power can be
 * judged from real sessions, without a cable, which would charge the phone and warm it.
 */
class SessionRecorder(private val context: Context) {
    private val folder = File(context.filesDir, FOLDER)
    private val start = System.currentTimeMillis()
    private val lines = StringBuilder()
    private var unplugged = 0
    private var unpluggedPictures = 0L
    private var energy = 0.0
    private val said = mutableMapOf<MemoryNotes, String>()
    private var waited = 0

    /** Whether there is a file of this session, which the player can send. */
    @Volatile var written = false
        private set

    /** What this session was played with, for the first line of its file. */
    var about = ""

    /** Which graphics driver it was, known only after the driver's test. */
    @Volatile var driver = ""
        @Synchronized set(value) {
            // The first line of the file may already have another one.
            if (written && value != field) lines.append("# started with driver: $value\n")
            field = value
        }

    @Synchronized
    fun add(numbers: Numbers, orders: Orders) {
        if (numbers.pictures <= 0) return
        val battery = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        val plugged = battery?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0
        val watts = if (plugged) null else watts(battery)
        if (watts != null) {
            unplugged++
            unpluggedPictures += numbers.pictures
            energy += watts
        }
        val memory = memory()
        lines.append(
            listOf(
                (System.currentTimeMillis() - start) / 1000, numbers.pictures, numbers.between, numbers.cpu, numbers.gpu, Meters.chipClock(),
                numbers.heat?.let { "%.2f".format(java.util.Locale.ROOT, it / 100f) }, numbers.temperature,
                watts?.let { "%.2f".format(java.util.Locale.ROOT, it) }, orders.limit, orders.shading.ordinal,
            ).plus(memory.take(3)).plus(numbers.fetched).plus(memory.drop(3)).plus(Presses.take()).plus(read(numbers.read)).plus(read(numbers.stored)).plus(numbers.waits).plus(Meters.coreLimit()).joinToString(",") { it?.toString() ?: "" },
        ).append('\n')
        addNotes()
    }

    /** One more second in which the game has not shown a picture yet. What a game does then can take minutes, or all of the memory. */
    @Synchronized
    fun waiting(numbers: Numbers) {
        if (++waited % 10 != 0) return
        val (free, swap, graphics, own, packed) = memory().map { it ?: "-" }
        lines.append("# no picture yet after ${(System.currentTimeMillis() - start) / 1000} s: processor ${numbers.cpu ?: "-"}% chip ${numbers.gpu ?: "-"}% free $free swap $swap graphics $graphics own $own packed $packed read ${read(numbers.read) ?: "-"} stored ${read(numbers.stored) ?: "-"}\n")
        addNotes()
    }

    private fun read(megabytes: Double?) = megabytes?.let { "%.1f".format(java.util.Locale.ROOT, it) }

    /** The last messages are often about why a game ended. When these lines are missing, Android has closed the app. */
    @Synchronized
    fun finish(gameId: String?, how: String) {
        addNotes(end = true)
        lines.append("# ended after ${(System.currentTimeMillis() - start) / 1000} s: $how\n")
        gameId?.let(::save)
    }

    /** The app starts the game once more in the same session, because of [why], and with [how]. */
    @Synchronized
    fun again(gameId: String?, why: String, how: String) {
        addNotes(end = true)
        lines.append("# started again after ${(System.currentTimeMillis() - start) / 1000} s: $why, now with $how\n")
        gameId?.let(::save)
    }

    @Synchronized
    fun note(text: String) {
        lines.append("# $text\n")
    }

    /** What the engine and the game's log have told since the last time. */
    private fun addNotes(end: Boolean = false) {
        for (text in Complaints.take(end)) lines.append("# message after ${(System.currentTimeMillis() - start) / 1000} s: $text\n")
        for ((name, notes) in listOf("graphics" to GraphicsMemory, "placed" to PlacedMemory, "largest" to LargestMemory, "told" to ToldMemory, "later" to LaterMemory, "upload" to UploadMemory, "chip" to ChipNotes, "sleeping" to SleepingMemory)) {
            val new = notes.said?.takeIf { it != said[notes] } ?: continue
            said[notes] = new
            lines.append("# $name memory after ${(System.currentTimeMillis() - start) / 1000} s:$new\n")
        }
    }

    /** Adds what is new to the file of this session. With a new file, removes the oldest ones. */
    @Synchronized
    fun save(gameId: String) {
        if (lines.isEmpty()) return
        try {
            folder.mkdirs()
            val file = File(folder, "$start-$gameId.csv")
            if (!file.exists()) {
                file.writeText("# ${about.replace('\n', ' ')}, driver: $driver\n$COLUMNS\n")
                folder.listFiles().orEmpty().sortedByDescending { it.name }.drop(KEPT).forEach { it.delete() }
            }
            file.appendText(lines.toString())
            lines.clear()
            written = true
        } catch (e: IOException) {
            Log.w("AndroPC", "the session was not written down", e)
        }
    }

    @Synchronized
    fun logPower() {
        if (unplugged >= 60) Log.i("AndroPC", "power: %.1f W, %.0f mJ for a picture".format(java.util.Locale.ROOT, energy / unplugged, 1000 * energy / unpluggedPictures))
    }

    /**
     * In MB, if the phone tells: what Android could still give away, what it could still move out, and what the graphics chip
     * holds. Then the game's own memory, what the memory that was moved out still takes after packing, and the part of the
     * first number that Samsung keeps for its camera, which no game can get.
     */
    private fun memory(): List<Int?> = try {
        val (free, swap, graphics, packed, camera, cameraFree) =
            megabytesIn(File("/proc/meminfo").readText(), listOf("MemAvailable", "SwapFree", "KgslShmemUsage", "zram0", "RbinCached", "RbinFree"))
        listOf(free, swap, graphics, memoryOfPrograms(), packed, if (camera == null) null else camera + (cameraFree ?: 0))
    } catch (_: IOException) {
        List(6) { null }
    }

    private operator fun <T> List<T>.component6() = this[5]

    private fun watts(battery: Intent?): Double? {
        val volts = battery?.getIntExtra(BatteryManager.EXTRA_VOLTAGE, 0)?.takeIf { it > 0 } ?: return null
        val current = context.getSystemService(BatteryManager::class.java).getLongProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW)
        if (current == 0L || current == Long.MIN_VALUE) return null
        // Android wants millionths of an ampere. Some phones, Samsung's among them, give thousandths.
        val amperes = kotlin.math.abs(current).let { if (it < 20_000) it / 1e3 else it / 1e6 }
        return amperes * volts / 1000
    }

    companion object {
        const val FOLDER = "sessions"
        private const val COLUMNS = "second,pictures,between,cpu,chip,clock,headroom,battery,watts,limit,shading,free,swap,graphics,fetched,own,packed,reserved,presses,read,stored,waits,cores"
        private const val KEPT = 30
    }
}

/** The lines called [names] in [text], which looks like Linux' "MemAvailable:  1234 kB". */
internal fun megabytesIn(text: String, names: List<String>): List<Int?> {
    val lines = text.lines().associate { it.substringBefore(':') to it.substringAfter(':') }
    return names.map { name -> lines[name]?.trim()?.substringBefore(' ')?.toLongOrNull()?.let { (it / 1024).toInt() } }
}
