package com.andropc.app.engine

import java.util.Locale

/**
 * What engine/gfxtest64/early.cpp measured: how long the graphics chip needs for one small step and one small draw, without
 * and with a sampler. The app's graphics driver has an old and a new way for those with a sampler, see engine/turnip.py.
 */
data class EarlyTimes(val step: Double, val sampledStep: Double, val draw: Double, val sampledDraw: Double) {
    /** How long the new way takes compared with the [old] one: 0.90 is a tenth less. What has no sampler is the same in both, so it shows how fast the chip ran. */
    fun comparedWith(old: EarlyTimes) = Compared(
        (sampledStep / step) / (old.sampledStep / old.step),
        (sampledDraw / draw) / (old.sampledDraw / old.draw),
    )

    data class Compared(val steps: Double, val draws: Double) {
        /** A difference this small may be chance, and then the new way stays. */
        val better get() = steps + draws <= 2 * 1.03

        override fun toString() = "%s steps %.2f draws %.2f".format(Locale.ROOT, if (better) NEW_WAY else OLD_WAY, steps, draws)
    }

    companion object {
        const val OLD_WAY = "0"
        const val NEW_WAY = "1"
        private val LINE = Regex("early: step ([0-9.]+) with a sampler ([0-9.]+) draw ([0-9.]+) with a sampler ([0-9.]+)")

        fun read(output: String): EarlyTimes? {
            val (step, sampledStep, draw, sampledDraw) = LINE.find(output)?.groupValues?.drop(1)?.map { it.toDoubleOrNull() ?: return null } ?: return null
            return EarlyTimes(step, sampledStep, draw, sampledDraw).takeIf { step > 0 && sampledStep > 0 && draw > 0 && sampledDraw > 0 }
        }
    }
}
