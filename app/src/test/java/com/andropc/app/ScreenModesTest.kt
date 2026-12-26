package com.andropc.app

import com.andropc.app.engine.ScreenMode
import com.andropc.app.engine.ScreenModes
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

class ScreenModesTest {
    /** The list as it is in Wine's win32u.so: sizes of 220 bytes, first with 32 bits for each pixel, then with 16. */
    private fun wineList() = ByteBuffer.allocate(6 * 220).order(ByteOrder.LITTLE_ENDIAN).apply {
        for (i in 0 until 6) {
            val (width, height) = listOf(640 to 480, 800 to 600, 1024 to 768)[i % 3]
            putInt(i * 220 + 68, 220)
            putInt(i * 220 + 72, 0x7C0080)
            listOf(if (i < 3) 32 else 16, width, height, 0, 60).forEachIndexed { at, value -> putInt(i * 220 + 168 + at * 4, value) }
        }
    }.array()

    private fun sizes(list: ByteArray): List<ScreenMode> {
        val data = ByteBuffer.wrap(list).order(ByteOrder.LITTLE_ENDIAN)
        return List(6) { ScreenMode(data.getInt(it * 220 + 172), data.getInt(it * 220 + 176), data.getInt(it * 220 + 184)) }
    }

    @Test
    fun changesOnlyTheListInTheLibrary() {
        val before = ByteArray(1000) { (it * 7).toByte() }
        val after = ByteArray(500) { (it * 11).toByte() }
        val file = File.createTempFile("win32u", ".so")
        try {
            file.writeBytes(before + wineList() + after)
            for (mode in listOf(ScreenMode(1950, 900, 120), ScreenMode(1560, 720, 60))) {
                ScreenModes.put(file, mode)
                val now = file.readBytes()
                assertArrayEquals(before, now.copyOfRange(0, 1000))
                assertArrayEquals(after, now.copyOfRange(1000 + 6 * 220, now.size))
                val list = now.copyOfRange(1000, 1000 + 6 * 220)
                val three = listOf(ScreenMode(640, 480, mode.hertz), ScreenMode(800, 600, mode.hertz), mode)
                assertEquals(three + three, sizes(list))
            }
        } finally {
            file.delete()
        }
    }

    @Test
    fun findsNoListWhereThereIsNone() = assertNull(ScreenModes.find(ByteArray(5000)))

    @Test
    fun fillsPhones() {
        assertEquals(ScreenMode(1560, 720, 120), ScreenMode.shapedLike(3120, 1440, 720, 120))
        assertEquals(ScreenMode(1950, 900, 120), ScreenMode.shapedLike(3120, 1440, 900, 120))
        assertEquals(ScreenMode(2340, 1080, 120), ScreenMode.shapedLike(3120, 1440, 1080, 120))
        // Never more rows than the phone has.
        assertEquals(ScreenMode(1600, 720, 90), ScreenMode.shapedLike(1600, 720, 1080, 90))
    }
}
