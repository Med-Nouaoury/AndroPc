package com.andropc.app.play

import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.FileChannel

/** What the app wants from a running game. A [limit] of 0 leaves the usual one. */
data class Orders(val limit: Int = 0, val shading: Shading = Shading.FULL)

/** The memory that the app shares with the graphics library in a game's process. The places in it are those of live.h. */
object Live {
    private const val LIMIT = 0
    private const val SHADING = 4
    private const val CAN_SHADE = 8
    private const val SIZE = 12L
    private var memory: ByteBuffer? = null

    /** Kept for a game that starts later. */
    @get:Synchronized
    @set:Synchronized
    var orders = Orders()
        set(value) {
            field = value
            write()
        }

    /** Whether the game has begun to draw on a chip that can give several pixels one color. */
    @get:Synchronized
    val canShade get() = memory?.getInt(CAN_SHADE) == 1

    /** A new start of Windows begins with what is ordered now. */
    @Synchronized
    @Throws(IOException::class)
    fun connect(file: File) {
        memory = RandomAccessFile(file, "rw").use {
            it.setLength(SIZE)
            it.channel.map(FileChannel.MapMode.READ_WRITE, 0, SIZE).order(ByteOrder.nativeOrder())
        }
        memory?.putInt(CAN_SHADE, 0)
        write()
    }

    private fun write() {
        memory?.putInt(LIMIT, orders.limit)?.putInt(SHADING, orders.shading.ordinal)
    }
}
