package com.andropc.app.pe

import java.io.EOFException
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.channels.SeekableByteChannel

class PeFormatException(message: String) : IOException(message)

enum class CpuArch { X86, X86_64, ARM64, OTHER }

data class PeInfo(
    val arch: CpuArch,
    val isDotNet: Boolean,
    /** Lower-case names of the DLLs the file imports, delay-loaded ones included. */
    val imports: Set<String>,
    /** Those of [imports] that the file only loads when it uses them, so it starts without them. */
    val delayed: Set<String> = emptySet(),
)

/** Reads the headers and import tables of a Windows EXE or DLL. */
object PeAnalyzer {
    private const val MAX_IMPORTS = 1024
    private const val MAX_NAME = 256

    private const val DIR_IMPORT = 1
    private const val DIR_RESOURCE = 2
    private const val DIR_DELAY_IMPORT = 13
    private const val DIR_CLR = 14

    fun analyze(channel: SeekableByteChannel): PeInfo {
        val program = open(channel)
        val image = program.image
        val imports = linkedSetOf<String>()
        val delayed = linkedSetOf<String>()
        // Packed or protected games can have broken import tables; keep what was readable.
        try {
            image.readNames(program.directory(DIR_IMPORT), 20, imports) { it.uint(12) }
        } catch (_: IOException) {
        }
        try {
            image.readNames(program.directory(DIR_DELAY_IMPORT), 32, delayed) {
                val name = it.uint(4)
                val usesRva = it.getInt(0) and 1 == 1
                if (usesRva || name == 0L) name else name - program.imageBase
            }
        } catch (_: IOException) {
        }
        return PeInfo(program.arch, isDotNet = program.directory(DIR_CLR) != 0L, imports = imports + delayed, delayed = delayed - imports)
    }

    /** The program's icon as an .ico file, or null when it has none. */
    fun icon(channel: SeekableByteChannel): ByteArray? {
        val program = open(channel)
        return IconReader.read(program.image, program.directory(DIR_RESOURCE))
    }

    private class Program(val arch: CpuArch, val imageBase: Long, val image: Image, val directory: (Int) -> Long)

    private fun open(channel: SeekableByteChannel): Program {
        val reader = Reader(channel)
        val dos = reader.at(0, 64)
        if (dos.getShort(0).toInt() != 0x5A4D) throw PeFormatException("no MZ signature")
        val peOffset = dos.uint(0x3C)

        val coff = reader.at(peOffset, 24)
        if (coff.getInt(0) != 0x4550) throw PeFormatException("no PE signature")
        val arch = when (coff.ushort(4)) {
            0x014C -> CpuArch.X86
            0x8664 -> CpuArch.X86_64
            0xAA64 -> CpuArch.ARM64
            else -> CpuArch.OTHER
        }
        val sectionCount = coff.ushort(6)
        val optionalSize = coff.ushort(20)
        val optionalOffset = peOffset + 24

        val optional = reader.at(optionalOffset, optionalSize)
        if (optionalSize < 96) throw PeFormatException("optional header too small")
        val plus = when (optional.ushort(0)) {
            0x10B -> false
            0x20B -> true
            else -> throw PeFormatException("unknown optional header")
        }
        val directories = if (plus) 112 else 96
        val imageBase = if (plus) optional.getLong(24) else optional.uint(28)
        val headersSize = optional.uint(60)

        fun directoryRva(index: Int): Long {
            val at = directories + index * 8
            return if (at + 8 <= optionalSize) optional.uint(at) else 0
        }

        val table = reader.at(optionalOffset + optionalSize, sectionCount * 40)
        val sections = List(sectionCount) { i ->
            Section(
                rva = table.uint(i * 40 + 12),
                rawSize = table.uint(i * 40 + 16),
                rawOffset = table.uint(i * 40 + 20),
            )
        }
        val image = Image(reader, sections, headersSize)
        return Program(arch, imageBase, image, ::directoryRva)
    }

    internal class Section(val rva: Long, val rawSize: Long, val rawOffset: Long)

    internal class Image(
        private val reader: Reader,
        private val sections: List<Section>,
        private val headersSize: Long,
    ) {
        private fun offsetOf(rva: Long): Long {
            if (rva in 0 until headersSize) return rva
            val section = sections.firstOrNull { rva >= it.rva && rva - it.rva < it.rawSize }
                ?: throw PeFormatException("address outside the file")
            return section.rawOffset + (rva - section.rva)
        }

        /** [size] bytes at an address in the running program. */
        fun at(rva: Long, size: Int): ByteBuffer = reader.at(offsetOf(rva), size)

        fun readNames(
            tableRva: Long,
            entrySize: Int,
            into: MutableSet<String>,
            nameRva: (ByteBuffer) -> Long,
        ) {
            if (tableRva == 0L) return
            for (i in 0 until MAX_IMPORTS) {
                val entry = reader.at(offsetOf(tableRva + i.toLong() * entrySize), entrySize)
                val name = nameRva(entry)
                if (name == 0L) return
                into += reader.asciiAt(offsetOf(name)).lowercase()
            }
        }
    }

    internal class Reader(private val channel: SeekableByteChannel) {
        fun at(offset: Long, size: Int): ByteBuffer {
            val buffer = fill(offset, size)
            if (buffer.limit() < size) throw EOFException("file is cut short")
            return buffer
        }

        fun asciiAt(offset: Long): String {
            val buffer = fill(offset, MAX_NAME)
            val text = StringBuilder()
            while (buffer.hasRemaining()) {
                val c = buffer.get().toInt() and 0xFF
                if (c == 0) return text.toString()
                if (c !in 0x20..0x7E) break
                text.append(c.toChar())
            }
            throw PeFormatException("bad import name")
        }

        private fun fill(offset: Long, size: Int): ByteBuffer {
            if (offset < 0 || offset > channel.size()) throw EOFException("offset outside the file")
            val buffer = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN)
            channel.position(offset)
            while (buffer.hasRemaining() && channel.read(buffer) >= 0) Unit
            buffer.flip()
            return buffer
        }
    }

    private fun ByteBuffer.uint(at: Int): Long = getInt(at).toLong() and 0xFFFFFFFFL
    private fun ByteBuffer.ushort(at: Int): Int = getShort(at).toInt() and 0xFFFF
}
