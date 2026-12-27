package com.andropc.app

import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Builds the smallest PE file that has headers, one section, import tables and icons, given by their side and content. */
fun buildPe(
    imports: List<String> = emptyList(),
    delayImports: List<String> = emptyList(),
    machine: Int = 0x8664,
    delayUsesAddresses: Boolean = false,
    dotNet: Boolean = false,
    icons: List<Pair<Int, ByteArray>> = emptyList(),
): ByteArray {
    val plus = machine != 0x014C
    val optionalSize = if (plus) 240 else 224
    val directories = if (plus) 112 else 96
    val imageBase = 0x400000L
    val sectionRva = 0x1000
    val sectionOffset = 0x400
    val b = ByteBuffer.allocate(0x2000).order(ByteOrder.LITTLE_ENDIAN)
    b.putShort(0, 0x5A4D)
    b.putInt(0x3C, 0x80)
    b.putInt(0x80, 0x4550)
    b.putShort(0x84, machine.toShort())
    b.putShort(0x86, 1)
    b.putShort(0x94, optionalSize.toShort())
    val opt = 0x98
    b.putShort(opt, (if (plus) 0x20B else 0x10B).toShort())
    if (plus) b.putLong(opt + 24, imageBase) else b.putInt(opt + 28, imageBase.toInt())
    b.putInt(opt + 60, sectionOffset)
    val section = opt + optionalSize
    b.putInt(section + 8, 0x1C00)
    b.putInt(section + 12, sectionRva)
    b.putInt(section + 16, 0x1C00)
    b.putInt(section + 20, sectionOffset)

    var names = 0x1000
    fun putName(text: String): Int {
        val at = names
        text.forEachIndexed { i, c -> b.put(sectionOffset + at + i, c.code.toByte()) }
        names += text.length + 1
        return sectionRva + at
    }
    if (imports.isNotEmpty()) {
        b.putInt(opt + directories + 8, sectionRva)
        imports.forEachIndexed { i, n -> b.putInt(sectionOffset + i * 20 + 12, putName(n)) }
    }
    if (delayImports.isNotEmpty()) {
        b.putInt(opt + directories + 13 * 8, sectionRva + 0x800)
        delayImports.forEachIndexed { i, n ->
            val at = sectionOffset + 0x800 + i * 32
            val rva = putName(n)
            b.putInt(at, if (delayUsesAddresses) 0 else 1)
            b.putInt(at + 4, if (delayUsesAddresses) (rva + imageBase).toInt() else rva)
        }
    }
    if (icons.isNotEmpty()) {
        val root = 0x1400
        b.putInt(opt + directories + 2 * 8, sectionRva + root)
        var free = 0
        fun put(size: Int) = free.also { free += size }
        fun folder(entries: List<Int>): Int {
            val at = put(16 + entries.size * 8)
            b.putShort(sectionOffset + root + at + 14, entries.size.toShort())
            entries.forEachIndexed { i, id -> b.putInt(sectionOffset + root + at + 16 + i * 8, id) }
            return at
        }
        fun link(folder: Int, index: Int, to: Int, isFolder: Boolean) =
            b.putInt(sectionOffset + root + folder + 20 + index * 8, if (isFolder) to or Int.MIN_VALUE else to)
        fun leaf(content: ByteArray): Int {
            val language = folder(listOf(1033))
            val place = put(16)
            link(language, 0, place, false)
            val data = put(content.size)
            b.putInt(sectionOffset + root + place, sectionRva + root + data)
            b.putInt(sectionOffset + root + place + 4, content.size)
            content.forEachIndexed { i, value -> b.put(sectionOffset + root + data + i, value) }
            return language
        }
        val kinds = folder(listOf(3, 14))
        val pictures = folder(icons.indices.map { it + 1 })
        val groups = folder(listOf(100))
        link(kinds, 0, pictures, true)
        link(kinds, 1, groups, true)
        icons.forEachIndexed { i, icon -> link(pictures, i, leaf(icon.second), true) }
        val group = ByteBuffer.allocate(6 + icons.size * 14).order(ByteOrder.LITTLE_ENDIAN)
        group.putShort(0).putShort(1).putShort(icons.size.toShort())
        icons.forEachIndexed { i, (side, content) ->
            group.put(side.toByte()).put(side.toByte()).put(0).put(0).putShort(1).putShort(32).putInt(content.size).putShort((i + 1).toShort())
        }
        link(groups, 0, leaf(group.array()), true)
    }
    if (dotNet) b.putInt(opt + directories + 14 * 8, sectionRva + 0xF00)
    return b.array()
}
