package com.andropc.app.pe

import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Takes the icon out of a Windows program. */
internal object IconReader {
    private const val TYPE_ICON = 3
    private const val TYPE_ICON_GROUP = 14
    private const val SUBFOLDER = 0x80000000L
    private const val MAX_ENTRIES = 4096
    private const val MAX_ICON = 4 * 1024 * 1024L

    /** The largest picture of the program's first icon, as an .ico file, or null when it has none. */
    fun read(image: PeAnalyzer.Image, resources: Long): ByteArray? {
        if (resources == 0L) return null
        val group = image.resource(resources, TYPE_ICON_GROUP, null) ?: return null
        if (group.limit() < 6) return null
        val count = group.getShort(4).toInt() and 0xFFFF
        val best = (0 until count).map { 6 + it * 14 }.filter { it + 14 <= group.limit() }
            .maxWithOrNull(compareBy({ side(group.get(it)) }, { group.getShort(it + 6) })) ?: return null
        val picture = image.resource(resources, TYPE_ICON, group.getShort(best + 12).toInt() and 0xFFFF) ?: return null
        val size = picture.remaining()
        // The same facts about the picture as in the program, then where it starts in this file.
        return ByteBuffer.allocate(22 + size).order(ByteOrder.LITTLE_ENDIAN)
            .putShort(0).putShort(1).putShort(1)
            .put(ByteArray(8) { i -> group.get(best + i) }).putInt(size).putInt(22)
            .put(picture).array()
    }

    /** 0 stands for 256. */
    private fun side(value: Byte) = (value.toInt() and 0xFF).let { if (it == 0) 256 else it }

    /** Resources are folders in folders: kind, number, language. Without [number] it is the first. */
    private fun PeAnalyzer.Image.resource(root: Long, kind: Int, number: Int?): ByteBuffer? {
        val numbers = folder(root).firstOrNull { it.first == kind.toLong() }?.second ?: return null
        val languages = folder(root + numbers % SUBFOLDER).firstOrNull { number == null || it.first == number.toLong() }?.second ?: return null
        val found = folder(root + languages % SUBFOLDER).firstOrNull()?.second ?: return null
        if (found >= SUBFOLDER) throw PeFormatException("resources too deep")
        val place = at(root + found, 8)
        val size = place.getInt(4).toLong() and 0xFFFFFFFFL
        if (size > MAX_ICON) throw PeFormatException("icon too large")
        return at(place.getInt(0).toLong() and 0xFFFFFFFFL, size.toInt())
    }

    /** The names and places of the entries. A name above [SUBFOLDER] is a text, which no icon needs. */
    @Throws(IOException::class)
    private fun PeAnalyzer.Image.folder(rva: Long): List<Pair<Long, Long>> {
        val head = at(rva, 16)
        val count = (head.getShort(12).toInt() and 0xFFFF) + (head.getShort(14).toInt() and 0xFFFF)
        if (count > MAX_ENTRIES) throw PeFormatException("too many resources")
        val entries = at(rva + 16, count * 8)
        return List(count) {
            (entries.getInt(it * 8).toLong() and 0xFFFFFFFFL) to (entries.getInt(it * 8 + 4).toLong() and 0xFFFFFFFFL)
        }
    }
}
