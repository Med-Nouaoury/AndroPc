package com.andropc.app.play

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.PowerManager
import android.util.Log
import com.andropc.app.engine.memoryOfPrograms
import java.io.File
import java.io.IOException

/** What our DirectX layer last said about the graphics memory of the running game: what it is taken for, in MB. */
object GraphicsMemory {
    @Volatile
    var said: String? = null
        private set

    /** Looks at a [line] of the game's log. */
    fun read(line: String) {
        if (line.contains(MARK)) said = line.substringAfter(MARK)
    }

    fun forget() {
        said = null
    }

    private const val MARK = "Playcrest memory:"
}

/**
 * Writes down what the phone did in every second of play, in files that stay on the phone. So speed, heat and power can be
 * judged from real sessions, without a cable, which would charge the phone and warm it.
 */
class SessionRecorder(private val context: Context) {
    private val folder = File(context.filesDir, FOLDER)
    private val start = System.currentTimeMillis()
    private val lines = StringBuilder()
    private var seconds = 0
    private var unplugged = 0
    private var unpluggedPictures = 0L
    private var energy = 0.0
    private var headroom = Float.NaN
    private var said: String? = null

    /** What this session was played with, for the first line of its file. */
    var about = ""

    @Synchronized
    fun add(numbers: Numbers, orders: Orders) {
        if (numbers.pictures <= 0) return
        val battery = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        val plugged = battery?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) != 0
        val watts = if (plugged) null else watts(battery)
        // Android answers this only now and then.
        if (seconds % 10 == 0) headroom = context.getSystemService(PowerManager::class.java).getThermalHeadroom(0)
        seconds++
        if (watts != null) {
            unplugged++
            unpluggedPictures += numbers.pictures
            energy += watts
        }
        val memory = memory()
        lines.append(
            listOf(
                (System.currentTimeMillis() - start) / 1000, numbers.pictures, numbers.between, numbers.cpu, numbers.gpu, Meters.chipClock(),
                headroom.takeUnless(Float::isNaN)?.let { "%.2f".format(java.util.Locale.ROOT, it) }, numbers.temperature,
                watts?.let { "%.2f".format(java.util.Locale.ROOT, it) }, orders.limit, orders.shading.ordinal,
            ).plus(memory.take(3)).plus(numbers.fetched).plus(memory.drop(3)).joinToString(",") { it?.toString() ?: "" },
        ).append('\n')
        GraphicsMemory.said?.takeIf { it != said }?.let {
            said = it
            lines.append("# graphics memory after ${(System.currentTimeMillis() - start) / 1000} s:$it\n")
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
                file.writeText("# ${about.replace('\n', ' ')}\n$COLUMNS\n")
                folder.listFiles().orEmpty().sortedByDescending { it.name }.drop(KEPT).forEach { it.delete() }
            }
            file.appendText(lines.toString())
            lines.clear()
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
        private const val COLUMNS = "second,pictures,between,cpu,chip,clock,headroom,battery,watts,limit,shading,free,swap,graphics,fetched,own,packed,reserved"
        private const val KEPT = 30
    }
}

/** The lines called [names] in [text], which looks like Linux' "MemAvailable:  1234 kB". */
internal fun megabytesIn(text: String, names: List<String>): List<Int?> {
    val lines = text.lines().associate { it.substringBefore(':') to it.substringAfter(':') }
    return names.map { name -> lines[name]?.trim()?.substringBefore(' ')?.toLongOrNull()?.let { (it / 1024).toInt() } }
}
