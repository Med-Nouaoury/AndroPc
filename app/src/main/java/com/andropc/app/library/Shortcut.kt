package com.andropc.app.library

import java.nio.BufferUnderflowException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Reads the shortcuts (.lnk) that setup programs put on the desktop and into the start menu. */
object Shortcut {
    private const val HEADER = 0x4C
    private const val HAS_ID_LIST = 0x1
    private const val HAS_LINK_INFO = 0x2
    private const val HAS_LOCAL_PATH = 0x1

    /** The first size of the part about the place that also has room for the path in UTF-16. */
    private const val WITH_UNICODE = 0x24

    /**
     * The Windows path of what it opens, or null when it has none. Letters outside ASCII are in an unknown code page
     * unless the shortcut also has them in UTF-16, and then come out as [UNKNOWN].
     */
    fun target(bytes: ByteArray): String? = try {
        read(ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN))?.takeIf { it.isNotEmpty() }
    } catch (_: IndexOutOfBoundsException) {
        null
    } catch (_: BufferUnderflowException) {
        null
    }

    private fun read(data: ByteBuffer): String? {
        if (data.getInt(0) != HEADER) return null
        val has = data.getInt(0x14)
        if (has and HAS_LINK_INFO == 0) return null
        val info = HEADER + if (has and HAS_ID_LIST == 0) 0 else 2 + (data.getShort(HEADER).toInt() and 0xFFFF)
        if (data.getInt(info + 8) and HAS_LOCAL_PATH == 0) return null
        if (data.getInt(info + 4) >= WITH_UNICODE) {
            val at = data.getInt(info + 28)
            if (at > 0) return wide(data, info + at) + data.getInt(info + 32).let { if (it > 0) wide(data, info + it) else "" }
        }
        // Usually the whole path is in the first of the two.
        return plain(data, info + data.getInt(info + 16)) + data.getInt(info + 24).let { if (it > 0) plain(data, info + it) else "" }
    }

    private fun plain(data: ByteBuffer, start: Int) = buildString {
        var at = start
        while (true) {
            val byte = data.get(at++).toInt() and 0xFF
            if (byte == 0) return@buildString
            append(if (byte < 0x80 && byte != '?'.code) byte.toChar() else UNKNOWN)
        }
    }

    private fun wide(data: ByteBuffer, start: Int) = buildString {
        var at = start
        while (true) {
            val letter = data.getChar(at)
            if (letter.code == 0) return@buildString
            append(letter)
            at += 2
        }
    }

    const val UNKNOWN = '\uFFFD'
}
