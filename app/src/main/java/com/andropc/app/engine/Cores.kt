package com.andropc.app.engine

import java.io.File
import java.io.IOException

/** The phone's processor has fast cores and slow ones. */
object Cores {
    /** For each core, how fast it can be, in kHz. 0 when the phone does not tell. */
    val speeds: List<Int> by lazy {
        List(Runtime.getRuntime().availableProcessors()) { core ->
            try {
                File("/sys/devices/system/cpu/cpu$core/cpufreq/cpuinfo_max_freq").readText().trim().toIntOrNull() ?: 0
            } catch (_: IOException) {
                0
            }
        }
    }

    /** The [count] fastest cores, a bit for each, as Wine's core reads it. Null for all of them. */
    fun mask(count: Int, speeds: List<Int> = this.speeds): String? {
        if (count <= 0 || count >= speeds.size) return null
        // Of cores that are equally fast, Android keeps the first ones for itself more often.
        val chosen = speeds.indices.sortedWith(compareByDescending<Int> { speeds[it] }.thenByDescending { it }).take(count)
        return chosen.fold(0L) { bits, core -> bits or (1L shl core) }.toString(16)
    }
}
