package com.andropc.app.engine

import kotlin.math.roundToInt

/** A size of the Windows screen in pixels, and how many pictures per second it can show. */
data class ScreenMode(val width: Int, val height: Int, val hertz: Int) {
    /** As engine/win32u/screen.c reads it. */
    override fun toString() = "${width}x${height}x$hertz"

    companion object {
        /** A screen with [rows] rows of pixels and the shape of a phone held sideways. */
        fun shapedLike(longSide: Int, shortSide: Int, rows: Int, hertz: Int): ScreenMode {
            val height = minOf(rows, shortSide) / 2 * 2
            return ScreenMode((height.toDouble() * longSide / shortSide / 2).roundToInt() * 2, height, hertz)
        }
    }
}
