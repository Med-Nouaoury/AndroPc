package com.andropc.app

import android.view.KeyEvent
import android.view.MotionEvent
import com.andropc.app.play.Desk
import com.andropc.app.play.Gamepad.Button
import com.andropc.app.play.Gamepad.Side
import com.andropc.app.play.PadKeys
import com.andropc.app.play.PadTarget
import com.andropc.app.play.RealPad
import com.andropc.app.play.Screen
import com.andropc.app.play.Screen.Key
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RealPadTest {
    private class Told : PadTarget {
        val all = mutableListOf<String>()

        fun take() = all.toList().also { all.clear() }

        override fun press(button: Button, down: Boolean) {
            all += (if (down) "+" else "-") + button
        }

        override fun pull(trigger: Side, amount: Float) {
            all += "$trigger $amount"
        }

        override fun tilt(stick: Side, x: Float, y: Float) {
            all += "$stick $x,$y"
        }
    }

    private val sticks = setOf(MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ)
    private val hat = setOf(MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y)

    private fun RealPad.at(vararg places: Pair<Int, Float>) = places.toMap().let { now -> move { now[it] ?: 0f } }

    @Test
    fun xboxController() {
        val told = Told()
        val pad = RealPad(sticks + hat + setOf(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_RTRIGGER), told)
        pad.at()
        assertEquals(emptyList<String>(), told.take())
        assertTrue(pad.key(KeyEvent.KEYCODE_BUTTON_A, true))
        // Android repeats a key that stays down.
        pad.key(KeyEvent.KEYCODE_BUTTON_A, true)
        assertEquals(listOf("+A"), told.take())
        // Says the same as the axis, without how far.
        pad.key(KeyEvent.KEYCODE_BUTTON_R2, true)
        assertEquals(emptyList<String>(), told.take())
        pad.at(MotionEvent.AXIS_RTRIGGER to 0.4f, MotionEvent.AXIS_Z to 0.5f, MotionEvent.AXIS_RZ to -1f, MotionEvent.AXIS_HAT_X to -1f)
        assertEquals(listOf("+LEFT", "RIGHT 0.4", "RIGHT 0.5,-1.0"), told.take())
        pad.release()
        assertEquals(setOf("-A", "-LEFT", "RIGHT 0.0", "RIGHT 0.0,0.0"), told.take().toSet())
        assertFalse(pad.key(KeyEvent.KEYCODE_VOLUME_UP, true))
        assertFalse(pad.key(KeyEvent.KEYCODE_BACK, true))
    }

    @Test
    fun triggersWithOtherNames() {
        val told = Told()
        val pad = RealPad(sticks + setOf(MotionEvent.AXIS_GAS, MotionEvent.AXIS_BRAKE), told)
        pad.at(MotionEvent.AXIS_BRAKE to 1f)
        assertEquals(listOf("LEFT 1.0"), told.take())
    }

    @Test
    fun triggersThatAreOnlyButtons() {
        val told = Told()
        val pad = RealPad(sticks + hat, told)
        pad.at()
        pad.key(KeyEvent.KEYCODE_BUTTON_L2, true)
        pad.key(KeyEvent.KEYCODE_BUTTON_L2, false)
        assertEquals(listOf("LEFT 1.0", "LEFT 0.0"), told.take())
    }

    /** Without a name for its axes, a controller has two pairs more, and one of them rests at the end. */
    @Test
    fun controllerWithoutNames() {
        val all = sticks + setOf(MotionEvent.AXIS_RX, MotionEvent.AXIS_RY)
        val told = Told()
        RealPad(all, told).apply {
            at(MotionEvent.AXIS_RX to -1f, MotionEvent.AXIS_RY to -1f)
            assertEquals(emptyList<String>(), told.take())
            at(MotionEvent.AXIS_RX to 0f, MotionEvent.AXIS_RY to -1f, MotionEvent.AXIS_Z to 1f)
            assertEquals(listOf("LEFT 0.5", "RIGHT 1.0,0.0"), told.take())
        }
        RealPad(all, told).apply {
            at(MotionEvent.AXIS_Z to -1f, MotionEvent.AXIS_RZ to -1f)
            assertEquals(emptyList<String>(), told.take())
            at(MotionEvent.AXIS_Z to -1f, MotionEvent.AXIS_RZ to 1f, MotionEvent.AXIS_RX to 0.25f)
            assertEquals(listOf("RIGHT 1.0", "RIGHT 0.25,0.0"), told.take())
        }
    }

    @Test
    fun anotherTargetStartsAtRest() {
        val first = Told()
        val second = Told()
        val pad = RealPad(sticks, first)
        pad.key(KeyEvent.KEYCODE_BUTTON_X, true)
        pad.target = second
        assertEquals(listOf("+X", "-X"), first.take())
        pad.key(KeyEvent.KEYCODE_BUTTON_X, true)
        assertEquals(listOf("+X"), second.take())
    }

    private class Heard : Desk {
        val all = mutableListOf<String>()

        fun take() = all.toList().also { all.clear() }

        override fun press(key: Key, down: Boolean) {
            all += (if (down) "+" else "-") + key
        }

        override fun press(button: Screen.Button, down: Boolean) {
            all += (if (down) "+mouse " else "-mouse ") + button
        }

        override fun look(x: Float, y: Float) {
            all += "look ${x.toInt()},${y.toInt()}"
        }
    }

    @Test
    fun playsWithKeysAndMouse() {
        val heard = Heard()
        val keys = PadKeys(heard)
        Button.entries.forEach { keys.press(it, true) }
        assertEquals(Button.entries.size, heard.take().toSet().size)
        keys.tilt(Side.LEFT, 0f, -1f)
        keys.tilt(Side.LEFT, 0.7f, -0.7f)
        keys.tilt(Side.LEFT, 0f, 0f)
        assertEquals(listOf("+W", "+D", "-W", "-D"), heard.take())
        listOf(0.4f, 0.6f, 0.4f, 0.2f).forEach { keys.pull(Side.RIGHT, it) }
        assertEquals(listOf("+mouse LEFT", "-mouse LEFT"), heard.take())
        keys.tilt(Side.RIGHT, 1f, 0f)
        keys.tilt(Side.RIGHT, 0.05f, 0.05f)
        assertEquals(listOf("look 1700,0", "look 0,0"), heard.take())
    }

    @Test
    fun aSmallTiltLooksSlowly() {
        val (x, _) = PadKeys.lookSpeed(0.3f, 0f)
        assertTrue("$x", x in 20f..120f)
    }
}
