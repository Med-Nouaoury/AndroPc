package com.andropc.app.ui

import com.andropc.app.play.Gamepad.Button

/** Where a part of the controller is: its middle and its size, in dp. */
internal data class Spot(val x: Float, val y: Float, val width: Float, val height: Float = width)

/**
 * Places the parts of an Xbox controller on a screen of [width] x [height] dp, for two thumbs and two index
 * fingers. With another [size] than 1 the parts stay where they are and are smaller or larger.
 */
internal class PadLayout(private val width: Float, private val height: Float, private val size: Float = 1f) {
    /** 1 on a phone like the Galaxy S24 Ultra, 832 x 384 dp. */
    val unit = minOf(height / 384, width / 780).coerceIn(0.85f, 1.35f)

    // Games show help and money in the corners above these.
    val leftTrigger = left(62f, top(124f), 86f, 44f, top = true)
    val leftBumper = left(154f, top(121f), 82f, 38f, top = true)
    val rightTrigger = right(62f, top(124f), 86f, 44f, top = true)
    val rightBumper = right(154f, top(121f), 82f, 38f, top = true)

    val leftStick = left(108f, bottom(150f), 140f)
    val rightStick = right(240f, bottom(70f), 116f)
    val cross = left(240f, bottom(70f), 116f)

    /** Pressing a stick down is a button of its own, because thumbs on glass press all the time. */
    val sticksDown = mapOf(
        Button.LEFT_STICK to left(200f, bottom(200f), 40f),
        Button.RIGHT_STICK to right(204f, bottom(208f), 40f),
    )

    private val letterSize = 56f
    val letters = mapOf(
        Button.Y to right(110f, bottom(200f), letterSize),
        Button.X to right(162f, bottom(148f), letterSize),
        Button.B to right(58f, bottom(148f), letterSize),
        Button.A to right(110f, bottom(96f), letterSize),
    )

    val view = middle(-54f)

    /** Opens the app's own menu. */
    val settings = middle(0f)
    val menu = middle(54f)

    val all get() = listOf(leftTrigger, leftBumper, rightTrigger, rightBumper, leftStick, rightStick, cross) +
        sticksDown.values + letters.values + view + settings + menu

    private fun left(x: Float, y: Float, w: Float, h: Float = w, top: Boolean = false) = spot(x * unit, y, w, h, top)
    private fun right(x: Float, y: Float, w: Float, h: Float = w, top: Boolean = false) = spot(width - x * unit, y, w, h, top)
    private fun spot(x: Float, y: Float, w: Float, h: Float, top: Boolean): Spot {
        // The two at the top are close together.
        val scale = unit * if (top) minOf(size, 1.08f) else size
        return Spot(x, y, w * scale, h * scale)
    }

    private fun middle(x: Float) = Spot(width / 2 + x * unit, BAR + 6 + SMALL / 2, SMALL)
    private fun top(y: Float) = y * unit
    private fun bottom(y: Float) = height - y * unit

    companion object {
        /** The height of the bar with numbers, with the space above it. */
        const val BAR = 38f

        const val SMALL = 38f
    }
}

/** The arrows of the cross for a finger at [x], [y], where 1 is its edge. Between two arrows both are held. */
internal fun crossButtons(x: Float, y: Float): Set<Button> = buildSet {
    val length = kotlin.math.hypot(x, y)
    if (length < 0.2f) return@buildSet
    val part = 0.4f * length
    if (y < -part) add(Button.UP)
    if (y > part) add(Button.DOWN)
    if (x < -part) add(Button.LEFT)
    if (x > part) add(Button.RIGHT)
}
