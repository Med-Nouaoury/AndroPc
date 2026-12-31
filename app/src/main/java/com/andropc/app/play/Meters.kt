package com.andropc.app.play

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.PowerManager
import android.system.Os
import android.system.OsConstants
import com.andropc.app.engine.waitsForCores
import com.andropc.app.engine.workOfPrograms
import java.io.File
import java.io.IOException
import kotlin.math.roundToInt

/** The numbers in the bar above a game. Null means that the phone does not tell. */
data class Numbers(
    val pictures: Int,
    /** Percent of all processor cores together that the game and Windows keep busy. */
    val cpu: Int?,
    /** Percent of the time that the graphics chip is busy. */
    val gpu: Int?,
    /** Of the battery, in degrees Celsius. */
    val temperature: Int?,
    /**
     * The heat that decides how fast Android lets the chips run, in percent of where it slows them down hard. Three percent
     * are about one degree. It is not the battery's: a cooler on the battery made that one 7 degrees colder and no game faster.
     */
    val heat: Int?,
    val battery: Int?,
    /** Pictures per second that the app has added between the game's own. */
    val between: Int = 0,
    /** How often per second the game stood still until Android had fetched back memory that it had moved out. */
    val fetched: Int? = null,
    /** MB per second that the game has read from its files. While it loads, this says whether it goes on. */
    val read: Double? = null,
    /** MB per second that came from the phone's storage, also for memory that engine/aside.h has put there. */
    val stored: Double? = null,
    /** Percent of one core that the game's threads together would have used as well, had a core been free. See [waitsForCores]. */
    val waits: Int? = null,
)

/** Measures what happens between one call of [read] and the next. */
class Meters(private val context: Context) {
    private val cores = Os.sysconf(OsConstants._SC_NPROCESSORS_CONF).coerceAtLeast(1)
    private var time = System.nanoTime()
    private var frames = Screen.frames()
    private var between = Screen.between()
    private var work = workOfPrograms()
    private var waits = waitsForCores()
    private var heat: Int? = null
    private var heatAsked = 0L

    fun read(): Numbers {
        val now = System.nanoTime()
        val seconds = (now - time) / 1e9
        val framesNow = Screen.frames()
        val betweenNow = Screen.between()
        val workNow = workOfPrograms()
        val waitsNow = waitsForCores()
        val battery = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        // Android does not answer more than once a second.
        if (now - heatAsked >= HEAT_PAUSE) {
            heatAsked = now
            heat = context.getSystemService(PowerManager::class.java).getThermalHeadroom(0).takeUnless(Float::isNaN)?.let { (it * 100).roundToInt() } ?: heat
        }
        val numbers = Numbers(
            pictures = ((framesNow - frames) / seconds + 0.5).toInt(),
            // Below 0 when a program ended and took its time along.
            cpu = ((workNow.seconds - work.seconds) / seconds / cores * 100).takeIf { it >= 0 }?.toInt()?.coerceAtMost(100),
            gpu = chipBusy(),
            temperature = battery?.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0)?.takeIf { it > 0 }?.let { (it + 5) / 10 },
            heat = heat,
            battery = battery?.let { it.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) * 100 / it.getIntExtra(BatteryManager.EXTRA_SCALE, 100) }
                ?.takeIf { it >= 0 },
            between = ((betweenNow - between) / seconds + 0.5).toInt(),
            fetched = ((workNow.fetched - work.fetched) / seconds).takeIf { it >= 0 }?.toInt(),
            read = ((workNow.read - work.read) / seconds / 1e6).takeIf { it >= 0 && workNow.read > 0 },
            stored = ((workNow.stored - work.stored) / seconds / 1e6).takeIf { it >= 0 && workNow.read > 0 },
            // Below 0 when threads ended.
            waits = ((waitsNow - waits) / seconds * 100).takeIf { it >= 0 && waitsNow > 0 }?.toInt(),
        )
        time = now
        frames = framesNow
        between = betweenNow
        work = workNow
        waits = waitsNow
        return numbers
    }

    companion object {
        private const val HEAT_PAUSE = 3_000_000_000L

        /** In percent, or null when the phone does not tell. */
        fun chipBusy(): Int? = gpuFiles.firstNotNullOfOrNull(::busyPercent)

        /** How fast Android lets the fastest core run now, in percent of what it can, or null when the phone does not tell. */
        fun coreLimit(): Int? {
            fun fastest(name: String) = (0 until 16).maxOfOrNull { core ->
                try {
                    File("/sys/devices/system/cpu/cpu$core/cpufreq/$name").readText().trim().toInt()
                } catch (_: IOException) {
                    0
                } catch (_: NumberFormatException) {
                    0
                }
            } ?: 0
            val most = fastest("cpuinfo_max_freq")
            return if (most > 0) (fastest("scaling_max_freq") * 100L / most).toInt().takeIf { it > 0 } else null
        }

        /** In MHz, or null when the phone does not tell. Only Adreno chips do. */
        fun chipClock(): Int? = try {
            File("/sys/class/kgsl/kgsl-3d0/clock_mhz").readText().trim().toIntOrNull()
        } catch (_: IOException) {
            null
        }

        /** Where drivers for Adreno and Mali chips say how busy they are. */
        private val gpuFiles = listOf(
            "/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage",
            "/sys/class/kgsl/kgsl-3d0/gpubusy",
            "/sys/kernel/gpu/gpu_busy",
            "/sys/class/misc/mali0/device/utilization",
        ).map(::File)

        private fun busyPercent(file: File): Int? = try {
            percentIn(file.readText())
        } catch (_: IOException) {
            null
        }
    }
}

/** Reads "37 %", or "370 1000" for 370 of 1000 parts of the time. */
internal fun percentIn(text: String): Int? {
    val numbers = Regex("\\d+").findAll(text).map { it.value.toLong() }.toList()
    return when (numbers.size) {
        1 -> numbers[0]
        2 -> if (numbers[1] > 0) numbers[0] * 100 / numbers[1] else 0
        else -> return null
    }.coerceIn(0, 100).toInt()
}
