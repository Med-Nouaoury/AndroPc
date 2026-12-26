package com.andropc.app.play

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import kotlin.math.hypot
import kotlin.math.roundToInt

/** An Xbox controller for Windows games. engine/gamepad/gamepad.c reads it from the same memory. */
class Gamepad(memory: ByteBuffer) {
    /** The bits that XInput has for them. */
    enum class Button(val bit: Int) {
        UP(0x1), DOWN(0x2), LEFT(0x4), RIGHT(0x8),
        MENU(0x10), VIEW(0x20), LEFT_STICK(0x40), RIGHT_STICK(0x80), LB(0x100), RB(0x200),
        A(0x1000), B(0x2000), X(0x4000), Y(0x8000),
    }

    enum class Side { LEFT, RIGHT }

    private val memory = memory.order(ByteOrder.LITTLE_ENDIAN)
    private var buttons = 0
    private var changes = 0

    init {
        for (i in 0 until SIZE) memory.put(i, 0)
        memory.putInt(CONNECTED, 1)
    }

    fun press(button: Button, down: Boolean) = change {
        buttons = if (down) buttons or button.bit else buttons and button.bit.inv()
        memory.putShort(BUTTONS, buttons.toShort())
    }

    fun pull(trigger: Side, down: Boolean) = change {
        memory.put(TRIGGERS + trigger.ordinal, if (down) -1 else 0)
    }

    /** Moves a stick. 1 is its edge; right and down count up, as on the screen. */
    fun move(stick: Side, x: Float, y: Float) = change {
        val at = STICKS + stick.ordinal * 4
        val (right, up) = stickValues(x, y)
        memory.putShort(at, right)
        memory.putShort(at + 2, up)
    }

    private fun change(write: () -> Unit) {
        write()
        memory.putInt(PACKET, ++changes)
    }

    companion object {
        const val SIZE = 20
        private const val CONNECTED = 0
        private const val PACKET = 4
        private const val BUTTONS = 8
        private const val TRIGGERS = 10
        private const val STICKS = 12

        /** Games ignore the first quarter of a real stick's way, because those never rest in the exact middle. */
        private const val IGNORED_BY_GAMES = 0.24f

        /** A finger does not hold still either. */
        private const val IGNORED = 0.08f

        internal fun stickValues(x: Float, y: Float): Pair<Short, Short> {
            val length = hypot(x, y)
            if (length < IGNORED) return Pair(0, 0)
            val far = ((length - IGNORED) / (1 - IGNORED)).coerceAtMost(1f)
            val scale = (IGNORED_BY_GAMES + (1 - IGNORED_BY_GAMES) * far) / length * Short.MAX_VALUE
            return Pair((x * scale).toInt16(), (-y * scale).toInt16())
        }

        private fun Float.toInt16() = roundToInt().coerceIn(-Short.MAX_VALUE.toInt(), Short.MAX_VALUE.toInt()).toShort()

        /** The controller of the running game. */
        @Volatile var current: Gamepad? = null
            private set

        /** Connects the controller. [file] stays the same file, because Windows programs may still have it open. */
        @Throws(IOException::class)
        fun connect(file: File) {
            RandomAccessFile(file, "rw").use {
                it.setLength(SIZE.toLong())
                current = Gamepad(it.channel.map(FileChannel.MapMode.READ_WRITE, 0, SIZE.toLong()))
            }
        }
    }
}
