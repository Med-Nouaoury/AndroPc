package com.andropc.app.play

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel
import kotlin.math.hypot
import kotlin.math.roundToInt

/** What the parts of a controller do. */
interface PadTarget {
    fun press(button: Gamepad.Button, down: Boolean)

    /** 1 is all the way. */
    fun pull(trigger: Gamepad.Side, amount: Float)

    /** Puts a real stick somewhere. 1 is its edge; right and down count up. */
    fun tilt(stick: Gamepad.Side, x: Float, y: Float)
}

/**
 * An Xbox controller for Windows games, one of those in the shared [memory]. The places in it are those of pads.h.
 * [announce] tells Windows that the one with this number changed.
 */
class Gamepad(private val memory: ByteBuffer, private val index: Int, private val announce: (ByteBuffer, Int) -> Unit) : PadTarget {
    /** The bits that XInput has for them. */
    enum class Button(val bit: Int) {
        UP(0x1), DOWN(0x2), LEFT(0x4), RIGHT(0x8),
        MENU(0x10), VIEW(0x20), LEFT_STICK(0x40), RIGHT_STICK(0x80), LB(0x100), RB(0x200),
        A(0x1000), B(0x2000), X(0x4000), Y(0x8000),
    }

    enum class Side { LEFT, RIGHT }

    private val start = index * SIZE
    private var buttons = 0

    /** Whether games see it. It is at rest after every change. */
    var connected = false
        set(value) {
            field = value
            buttons = 0
            change {
                for (at in BUTTONS until SIZE step 4) memory.putInt(start + at, 0)
                memory.putInt(start + CONNECTED, if (value) 1 else 0)
            }
        }

    override fun press(button: Button, down: Boolean) = change {
        Presses.add(down)
        buttons = if (down) buttons or button.bit else buttons and button.bit.inv()
        memory.putShort(start + BUTTONS, buttons.toShort())
    }

    override fun pull(trigger: Side, amount: Float) = change {
        memory.put(start + TRIGGERS + trigger.ordinal, (amount.coerceIn(0f, 1f) * 255).roundToInt().toByte())
    }

    override fun tilt(stick: Side, x: Float, y: Float) = set(stick, Pair((x * Short.MAX_VALUE).toInt16(), (-y * Short.MAX_VALUE).toInt16()))

    /** Moves the stick on the screen, where every small way of a finger should count. Otherwise the same as [tilt]. */
    fun move(stick: Side, x: Float, y: Float) = set(stick, stickValues(x, y))

    private fun set(stick: Side, values: Pair<Short, Short>) = change {
        val at = start + STICKS + stick.ordinal * 4
        memory.putShort(at, values.first)
        memory.putShort(at + 2, values.second)
    }

    /** How strongly the game wants the slow and the fast motor to turn, up to 65535. */
    val rumble get() = Pair(memory.getShort(start + RUMBLE).toInt() and 0xFFFF, memory.getShort(start + RUMBLE + 2).toInt() and 0xFFFF)

    private fun change(write: () -> Unit) {
        write()
        announce(memory, index)
    }

    companion object {
        /** How many controllers Windows can have, and the bytes for each. */
        const val COUNT = 4
        const val SIZE = 32

        /** After them comes the number of changes. */
        const val MEMORY = COUNT * SIZE + 4
        private const val CONNECTED = 0
        private const val BUTTONS = 8
        private const val TRIGGERS = 10
        private const val STICKS = 12
        private const val RUMBLE = 20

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

        /** Those of the running game. The first one is always there, and is also the one on the screen. */
        @Volatile var all = emptyList<Gamepad>()
            private set

        val current get() = all.firstOrNull()

        internal fun of(memory: ByteBuffer, announce: (ByteBuffer, Int) -> Unit): List<Gamepad> {
            memory.order(ByteOrder.LITTLE_ENDIAN)
            return List(COUNT) { Gamepad(memory, it, announce) }.onEachIndexed { i, pad -> pad.connected = i == 0 }
        }

        /** Connects them. [file] stays the same file, because Windows programs may still have it open. */
        @Throws(IOException::class)
        fun connect(file: File) {
            RandomAccessFile(file, "rw").use {
                it.setLength(MEMORY.toLong())
                all = of(it.channel.map(FileChannel.MapMode.READ_WRITE, 0, MEMORY.toLong()), Screen::announcePad)
            }
        }
    }
}
