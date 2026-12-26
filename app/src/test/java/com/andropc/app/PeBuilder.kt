package com.andropc.app

import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Builds the smallest PE file that has headers, one section and import tables. */
fun buildPe(
    imports: List<String> = emptyList(),
    delayImports: List<String> = emptyList(),
    machine: Int = 0x8664,
    delayUsesAddresses: Boolean = false,
    dotNet: Boolean = false,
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
    if (dotNet) b.putInt(opt + directories + 14 * 8, sectionRva + 0xF00)
    return b.array()
}
