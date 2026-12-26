package com.andropc.app

import com.andropc.app.play.Screen.Key
import com.andropc.app.ui.Control
import com.andropc.app.ui.SideStrips
import com.andropc.app.ui.mainKeys
import com.andropc.app.ui.menuKeys
import com.andropc.app.ui.moreKeys
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ControlsTest {
    private val controls = (menuKeys + mainKeys + moreKeys).flatten()

    /** The keys in the settings that GTA IV saves, without the two for chatting with other players. */
    @Test
    fun hasEveryKeyOfGtaIv() {
        val wanted = listOf(
            0xC8, 0x1C, 0x0E, 0xD0, 0xCB, 0xCD, 0x14, 0x2E, 0x2F, 0x19, // Phone, map and camera
            0x12, 0x1E, 0x20, 0x11, 0x1F, 0x2A, 0x39, 0x1D, 0x21, 0x10, 0x13, // On foot
            0x2C, 0x22, 0x23, 0x3A, 0x2D, 0x30, 0x31, // In a car
            0x48, 0x50, 0x4B, 0x4D, // In a helicopter
        ) + (0x02..0x0B) // Weapons
        val onStick = listOf(Key.W, Key.A, Key.S, Key.D)
        val offered = (controls.filterIsInstance<Control.Press>().map { it.key } + onStick)
            .map { (it.scan and 0xFF) or (if (it.scan > 0xFF) 0x80 else 0) }
        assertEquals(emptySet<Int>(), wanted.toSet() - offered.toSet())
    }

    @Test
    fun offersNothingTwice() = assertEquals(controls.size, controls.toSet().size)

    @Test
    fun staysBesideThePictureOnPhones() {
        // Galaxy S24 Ultra, and common sizes from 19:9 to 21:9.
        for ((width, height) in listOf(832f to 384f, 780f to 360f, 800f to 360f, 915f to 412f, 960f to 411f)) {
            val sizes = SideStrips.of(width, height)
            assertTrue("$width x $height: $sizes", sizes.width <= (width - height * 4 / 3) / 2 + 0.01f)
            assertTrue("$width x $height: $sizes", sizes.button >= 40)
            assertFits(sizes, height)
        }
    }

    @Test
    fun staysUsableOnWideScreens() {
        for ((width, height) in listOf(640f to 360f, 1024f to 768f)) {
            val sizes = SideStrips.of(width, height)
            assertTrue("$width x $height: $sizes", sizes.button >= 38 && sizes.stick >= 110)
            assertFits(sizes, height)
        }
    }

    private fun assertFits(sizes: SideStrips, height: Float) {
        val room = height - 2 * SideStrips.END + 0.01f
        for (rows in listOf(mainKeys, moreKeys).map { it.size }) {
            val gap = SideStrips.rowGap(sizes.button, rows, height)
            assertTrue("$rows rows at $height", rows * sizes.button + (rows - 1) * gap <= room)
        }
        assertTrue("left at $height", menuKeys.size * (sizes.button + SideStrips.GAP) + sizes.stick <= room)
    }
}
