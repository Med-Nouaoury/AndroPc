package com.andropc.app.engine

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.roundToInt

/** A size of the Windows screen in pixels, and how many pictures per second it can show. */
data class ScreenMode(val width: Int, val height: Int, val hertz: Int) {
    companion object {
        /** A screen with [rows] rows of pixels and the shape of a phone held sideways. */
        fun shapedLike(longSide: Int, shortSide: Int, rows: Int, hertz: Int): ScreenMode {
            val height = minOf(rows, shortSide) / 2 * 2
            return ScreenMode((height.toDouble() * longSide / shortSide / 2).roundToInt() * 2, height, hertz)
        }
    }
}

/**
 * The list of screen sizes inside Wine's win32u.so. Without a display driver Wine offers this list,
 * which ends at 1024x768 with 60 pictures per second, and has no setting to change it.
 */
object ScreenModes {
    /**
     * Makes [mode] the size of the Windows screen. Games can still choose one of the two small sizes.
     * Wine must not be running.
     */
    @Throws(IOException::class)
    fun put(library: File, mode: ScreenMode) {
        val bytes = library.readBytes()
        val start = find(bytes) ?: throw IOException("no list of screen sizes in $library")
        val list = bytes.copyOfRange(start, start + SIZE * COUNT)
        val wanted = with(list.copyOf(), mode)
        if (!wanted.contentEquals(list)) {
            RandomAccessFile(library, "rw").use {
                it.seek(start.toLong())
                it.write(wanted)
            }
        }
    }

    /** [list] is three sizes with 32 bits for each pixel, then the same with 16. Windows starts with the third. */
    internal fun with(list: ByteArray, mode: ScreenMode): ByteArray {
        val sizes = listOf(ScreenMode(640, 480, mode.hertz), ScreenMode(800, 600, mode.hertz), mode)
        val out = ByteBuffer.wrap(list).order(ByteOrder.LITTLE_ENDIAN)
        for (i in 0 until COUNT) {
            val size = sizes[i % sizes.size]
            out.putInt(i * SIZE + WIDTH, size.width)
            out.putInt(i * SIZE + HEIGHT, size.height)
            out.putInt(i * SIZE + HERTZ, size.hertz)
        }
        return list
    }

    /** Finds the list by what [with] never changes. */
    internal fun find(bytes: ByteArray): Int? {
        val data = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN)
        val found = (0..bytes.size - SIZE * COUNT step 4).filter { start ->
            (0 until COUNT).all { i ->
                val entry = start + i * SIZE
                data.getInt(entry + ENTRY_SIZE) == SIZE && data.getInt(entry + FIELDS) == USED_FIELDS &&
                    data.getInt(entry + BITS) == if (i < COUNT / 2) 32 else 16
            }
        }
        return found.singleOrNull()
    }

    // Where the parts of a DEVMODEW are, and its size.
    private const val SIZE = 220
    private const val ENTRY_SIZE = 68
    private const val FIELDS = 72
    private const val BITS = 168
    private const val WIDTH = 172
    private const val HEIGHT = 176
    private const val HERTZ = 184
    private const val COUNT = 6

    /** DM_DISPLAYORIENTATION, DM_BITSPERPEL, DM_PELSWIDTH, DM_PELSHEIGHT, DM_DISPLAYFLAGS and DM_DISPLAYFREQUENCY. */
    private const val USED_FIELDS = 0x7C0080
}
