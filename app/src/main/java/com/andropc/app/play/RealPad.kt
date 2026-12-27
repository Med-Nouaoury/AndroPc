package com.andropc.app.play

import android.view.KeyEvent
import android.view.MotionEvent
import com.andropc.app.play.Gamepad.Button
import com.andropc.app.play.Gamepad.Side
import kotlin.math.abs

/**
 * Turns what Android says about a real controller into the parts of an Xbox controller. Android knows most of them by
 * name. For the others it only passes on numbers, and this goes by what they have in common.
 * [axes] are those that the controller has.
 */
class RealPad(private val axes: Set<Int>, target: PadTarget) {
    /** Another one starts at rest. */
    var target = target
        set(value) {
            if (field === value) return
            release()
            field = value
        }

    private val keys = mutableSetOf<Button>()
    private var cross = emptySet<Button>()
    private var told = emptySet<Button>()
    private val pulledByKey = BooleanArray(2)
    private val pulledByAxis = FloatArray(2)
    private val pulled = FloatArray(2)
    private val sticks = FloatArray(4)
    private var layout: Layout? = null

    /** The axes of the right stick, and of the triggers with their value at rest. */
    private class Layout(val rightX: Int?, val rightY: Int?, val left: List<Int>, val right: List<Int>, val rest: Float)

    /** False when it is no part of a controller. */
    fun key(code: Int, down: Boolean): Boolean {
        val button = BUTTONS[code]
        val trigger = TRIGGERS[code]
        when {
            button != null -> if (down) keys += button else keys -= button
            trigger != null -> pulledByKey[trigger.ordinal] = down
            else -> return false
        }
        tell()
        return true
    }

    /** [value] gives where each axis is now. */
    fun move(value: (Int) -> Float) {
        val layout = layout ?: layoutFor(value).also { layout = it }
        cross = crossOf(value(MotionEvent.AXIS_HAT_X), value(MotionEvent.AXIS_HAT_Y))
        fun amount(places: List<Int>) = places.maxOfOrNull { (value(it) - layout.rest) / (1 - layout.rest) } ?: 0f
        pulledByAxis[0] = amount(layout.left)
        pulledByAxis[1] = amount(layout.right)
        tell()
        tilt(Side.LEFT, value(MotionEvent.AXIS_X), value(MotionEvent.AXIS_Y))
        tilt(Side.RIGHT, layout.rightX?.let(value) ?: 0f, layout.rightY?.let(value) ?: 0f)
    }

    /** Lets go of everything, for example when the player opens the menu. */
    fun release() {
        keys.clear()
        cross = emptySet()
        pulledByKey.fill(false)
        pulledByAxis.fill(0f)
        tell()
        tilt(Side.LEFT, 0f, 0f)
        tilt(Side.RIGHT, 0f, 0f)
    }

    private fun tell() {
        val now = keys + cross
        (told - now).forEach { target.press(it, false) }
        (now - told).forEach { target.press(it, true) }
        told = now
        for (side in Side.entries) {
            // Many controllers say it in both ways, and only the axis knows how far.
            val analog = layout?.let { if (side == Side.LEFT) it.left else it.right }.orEmpty().isNotEmpty()
            val amount = if (analog) pulledByAxis[side.ordinal] else if (pulledByKey[side.ordinal]) 1f else 0f
            if (amount == pulled[side.ordinal]) continue
            pulled[side.ordinal] = amount
            target.pull(side, amount)
        }
    }

    private fun tilt(side: Side, x: Float, y: Float) {
        val at = side.ordinal * 2
        if (sticks[at] == x && sticks[at + 1] == y) return
        sticks[at] = x
        sticks[at + 1] = y
        target.tilt(side, x, y)
    }

    private fun layoutFor(value: (Int) -> Float): Layout {
        val z = listOf(MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ).takeIf(axes::containsAll)
        val r = listOf(MotionEvent.AXIS_RX, MotionEvent.AXIS_RY).takeIf(axes::containsAll)
        val left = listOf(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE).filter(axes::contains)
        val right = listOf(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS).filter(axes::contains)
        if (left.isNotEmpty() && right.isNotEmpty() || z == null || r == null) return (z ?: r).let { Layout(it?.get(0), it?.get(1), left, right, 0f) }
        // One of the two pairs is the triggers. They rest at one end, where a stick hardly ever is.
        val (stick, triggers) = if (z.all { value(it) < -0.9f }) Pair(r, z) else Pair(z, r)
        return Layout(stick[0], stick[1], listOf(triggers[0]), listOf(triggers[1]), -1f)
    }

    companion object {
        private val TRIGGERS = mapOf(
            KeyEvent.KEYCODE_BUTTON_L2 to Side.LEFT, KeyEvent.KEYCODE_BUTTON_R2 to Side.RIGHT,
            KeyEvent.KEYCODE_BUTTON_7 to Side.LEFT, KeyEvent.KEYCODE_BUTTON_8 to Side.RIGHT,
        )

        /** Those with numbers are in the order that most controllers without names have. */
        private val BUTTONS = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to Button.A, KeyEvent.KEYCODE_BUTTON_B to Button.B,
            KeyEvent.KEYCODE_BUTTON_X to Button.X, KeyEvent.KEYCODE_BUTTON_Y to Button.Y,
            KeyEvent.KEYCODE_BUTTON_L1 to Button.LB, KeyEvent.KEYCODE_BUTTON_R1 to Button.RB,
            KeyEvent.KEYCODE_BUTTON_THUMBL to Button.LEFT_STICK, KeyEvent.KEYCODE_BUTTON_THUMBR to Button.RIGHT_STICK,
            KeyEvent.KEYCODE_BUTTON_SELECT to Button.VIEW, KeyEvent.KEYCODE_BUTTON_START to Button.MENU,
            KeyEvent.KEYCODE_DPAD_UP to Button.UP, KeyEvent.KEYCODE_DPAD_DOWN to Button.DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT to Button.LEFT, KeyEvent.KEYCODE_DPAD_RIGHT to Button.RIGHT,
            KeyEvent.KEYCODE_BUTTON_1 to Button.X, KeyEvent.KEYCODE_BUTTON_2 to Button.A,
            KeyEvent.KEYCODE_BUTTON_3 to Button.B, KeyEvent.KEYCODE_BUTTON_4 to Button.Y,
            KeyEvent.KEYCODE_BUTTON_5 to Button.LB, KeyEvent.KEYCODE_BUTTON_6 to Button.RB,
            KeyEvent.KEYCODE_BUTTON_9 to Button.VIEW, KeyEvent.KEYCODE_BUTTON_10 to Button.MENU,
            KeyEvent.KEYCODE_BUTTON_11 to Button.LEFT_STICK, KeyEvent.KEYCODE_BUTTON_12 to Button.RIGHT_STICK,
        )

        private fun crossOf(x: Float, y: Float) = buildSet {
            if (abs(x) > 0.5f) add(if (x < 0) Button.LEFT else Button.RIGHT)
            if (abs(y) > 0.5f) add(if (y < 0) Button.UP else Button.DOWN)
        }
    }
}
