package com.andropc.app

import com.andropc.app.engine.Work
import com.andropc.app.engine.workIn
import com.andropc.app.play.Gamepad
import com.andropc.app.play.Gamepad.Button
import com.andropc.app.play.Gamepad.Side
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.megabytesIn
import com.andropc.app.play.percentIn
import com.andropc.app.ui.PadLayout
import com.andropc.app.ui.Spot
import com.andropc.app.ui.crossButtons
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.abs
import kotlin.math.hypot

class GamepadTest {
    /** The places are those of struct shared in engine/gamepad/gamepad.c. */
    @Test
    fun writesWhatWindowsReads() {
        val memory = ByteBuffer.allocate(Gamepad.MEMORY)
        val told = mutableListOf<Int>()
        val pads = Gamepad.of(memory) { _, number -> told += number }
        val pad = pads[0]
        val read = memory.duplicate().order(ByteOrder.LITTLE_ENDIAN)
        assertEquals(listOf(1, 0, 0, 0), List(4) { read.getInt(it * 32) })
        told.clear()
        pad.press(Button.A, true)
        pad.press(Button.LB, true)
        pad.press(Button.Y, true)
        pad.press(Button.A, false)
        assertEquals(0x8100.toShort(), read.getShort(8))
        pad.pull(Side.RIGHT, 1f)
        assertEquals(listOf<Byte>(0, -1), listOf(read.get(10), read.get(11)))
        pad.move(Side.LEFT, 0f, -1f)
        pad.move(Side.RIGHT, -1f, 0f)
        assertEquals(listOf<Short>(0, 32767, -32767, 0), List(4) { read.getShort(12 + 2 * it) })
        pad.move(Side.LEFT, 0f, 0f)
        assertEquals(0.toShort(), read.getShort(14))
        assertEquals(List(8) { 0 }, told)

        pads[2].connected = true
        pads[2].pull(Side.LEFT, 0.2f)
        pads[2].tilt(Side.LEFT, 0.1f, -0.5f)
        assertEquals(listOf(1, 51), listOf(read.getInt(64), read.get(74).toInt()))
        assertEquals(listOf<Short>(3277, 16384), List(2) { read.getShort(76 + 2 * it) })
        read.putInt(84, 0xFFFF_0010.toInt())
        assertEquals(Pair(16, 65535), pads[2].rumble)
        assertEquals(Pair(0, 0), pads[0].rumble)
        pads[2].connected = false
        assertEquals(List(8) { 0 }, List(8) { read.getInt(64 + 4 * it) })
    }

    @Test
    fun smallMovesOfAStickCount() {
        val (x, y) = Gamepad.stickValues(0.12f, 0f)
        assertTrue("$x", x > 7849) // XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE
        assertEquals(0.toShort(), y)
        assertEquals(Pair<Short, Short>(0, 0), Gamepad.stickValues(0.05f, 0.05f))
    }

    @Test
    fun crossHoldsTwoArrowsInTheCorners() {
        assertEquals(setOf(Button.UP), crossButtons(0f, -0.9f))
        assertEquals(setOf(Button.UP, Button.RIGHT), crossButtons(0.6f, -0.6f))
        assertEquals(emptySet<Button>(), crossButtons(0.1f, 0f))
    }

    @Test
    fun partsStayApartAndOnTheScreen() {
        // Galaxy S24 Ultra, other phones, a small one and a tablet.
        for ((width, height) in listOf(832f to 384f, 780f to 360f, 915f to 412f, 960f to 411f, 667f to 360f, 1024f to 768f)) {
            for (size in listOf(1f, PlayOptions.BUTTON_SIZE.first / 100f, PlayOptions.BUTTON_SIZE.last / 100f)) {
                val layout = PadLayout(width, height, size)
                for (spot in layout.all) {
                    assertTrue("$width x $height: $spot", spot.x - spot.width / 2 >= 0 && spot.x + spot.width / 2 <= width)
                    assertTrue("$width x $height: $spot", spot.y - spot.height / 2 >= 0 && spot.y + spot.height / 2 <= height)
                    assertTrue("$width x $height: $spot", minOf(spot.width, spot.height) >= 32 * minOf(size, 1f))
                }
                for ((i, one) in layout.all.withIndex()) for (other in layout.all.drop(i + 1)) {
                    assertTrue("$width x $height at $size: $one and $other", apart(one, other))
                }
            }
        }
    }

    private fun apart(one: Spot, other: Spot): Boolean {
        val x = abs(one.x - other.x)
        val y = abs(one.y - other.y)
        val round = one.width == one.height && other.width == other.height
        if (round) return hypot(x, y) >= (one.width + other.width) / 2
        return x >= (one.width + other.width) / 2 || y >= (one.height + other.height) / 2
    }

    @Test
    fun readsHowBusyTheGraphicsChipIs() {
        assertEquals(37, percentIn("37 %\n"))
        assertEquals(37, percentIn("  370   1000\n"))
        assertEquals(0, percentIn("0 0"))
        assertNull(percentIn(""))
    }

    @Test
    fun readsMemory() {
        val text = "MemTotal:       11902464 kB\nMemAvailable:    2048000 kB\nSwapFree:              0 kB\nHugePages_Total:       0\n"
        assertEquals(listOf(2000, 0, null), megabytesIn(text, listOf("MemAvailable", "SwapFree", "KgslShmemUsage")))
    }

    @Test
    fun readsWhatAProgramUsed() {
        // A name may hold spaces and brackets.
        val stat = "4242 (Game (x64).exe) S 1 4242 4242 0 -1 4194560 90000 0 1234 0 1500 250 0 0 10 -10 57 0 123456 9000000000 700000\n"
        assertEquals(Work(17.5, 1234), workIn(stat))
        assertEquals(Work(20.0, 1300), Work(17.5, 1234) + Work(2.5, 66))
    }
}
