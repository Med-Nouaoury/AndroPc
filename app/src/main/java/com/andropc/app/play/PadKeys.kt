package com.andropc.app.play

import com.andropc.app.play.Gamepad.Button
import com.andropc.app.play.Gamepad.Side
import com.andropc.app.play.Screen.Key
import kotlin.math.hypot
import kotlin.math.pow

/** The keyboard and the mouse of Windows. */
interface Desk {
    fun press(key: Key, down: Boolean)
    fun press(button: Screen.Button, down: Boolean)

    /** Keeps the mouse going, in pixels per second. */
    fun look(x: Float, y: Float)
}

/** Lets a controller play games that only know keyboard and mouse. The keys are those that most of them use. */
class PadKeys(private val desk: Desk) : PadTarget {
    private var walking = emptySet<Key>()
    private val pulled = BooleanArray(2)

    override fun press(button: Button, down: Boolean) = desk.press(KEYS.getValue(button), down)

    override fun pull(trigger: Side, amount: Float) {
        // Lets go later than it presses, so that a finger in between does not press many times.
        val down = amount > if (pulled[trigger.ordinal]) 0.3f else 0.5f
        if (down == pulled[trigger.ordinal]) return
        pulled[trigger.ordinal] = down
        desk.press(if (trigger == Side.LEFT) Screen.Button.RIGHT else Screen.Button.LEFT, down)
    }

    override fun tilt(stick: Side, x: Float, y: Float) {
        if (stick == Side.RIGHT) {
            val (right, down) = lookSpeed(x, y)
            desk.look(right, down)
            return
        }
        val keys = stickKeys(x, y)
        (walking - keys).forEach { desk.press(it, false) }
        (keys - walking).forEach { desk.press(it, true) }
        walking = keys
    }

    companion object {
        private val KEYS = mapOf(
            Button.A to Key.SPACE, Button.B to Key.CONTROL, Button.X to Key.R, Button.Y to Key.E,
            Button.LB to Key.Q, Button.RB to Key.F, Button.LEFT_STICK to Key.SHIFT, Button.RIGHT_STICK to Key.C,
            Button.VIEW to Key.TAB, Button.MENU to Key.ESCAPE,
            Button.UP to Key.UP, Button.DOWN to Key.DOWN, Button.LEFT to Key.LEFT, Button.RIGHT to Key.RIGHT,
        )
        private const val FASTEST = 1700f
        private const val IGNORED = 0.12f

        /** Slow near the middle, to aim, and fast at the edge, to turn round. */
        internal fun lookSpeed(x: Float, y: Float): Pair<Float, Float> {
            val length = hypot(x, y)
            if (length < IGNORED) return Pair(0f, 0f)
            val far = ((length - IGNORED) / (1 - IGNORED)).coerceAtMost(1f)
            val scale = far.pow(1.8f) * FASTEST / length
            return Pair(x * scale, y * scale)
        }
    }
}

/** The keys for a stick position, where 1 is the edge of the stick. Down and right count up. */
internal fun stickKeys(x: Float, y: Float): Set<Key> = buildSet {
    val length = hypot(x, y)
    if (length < 0.25f) return@buildSet
    // Each key covers a bit more than a quarter of the circle, so that corners hold two.
    val part = 0.4f * length
    if (y < -part) add(Key.W)
    if (y > part) add(Key.S)
    if (x < -part) add(Key.A)
    if (x > part) add(Key.D)
}
