package com.andropc.app

import com.andropc.app.library.strongestColor
import com.andropc.app.pe.PeAnalyzer
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.file.Files
import kotlin.random.Random

class IconReaderTest {
    private fun icon(bytes: ByteArray): ByteArray? {
        val file = Files.createTempFile("andropc", ".exe")
        try {
            Files.write(file, bytes)
            return Files.newByteChannel(file).use(PeAnalyzer::icon)
        } finally {
            Files.delete(file)
        }
    }

    private val small = ByteArray(40) { 1 }
    private val large = ByteArray(300) { (it * 3).toByte() }

    @Test
    fun takesTheLargestPicture() {
        for (machine in listOf(0x014C, 0x8664)) {
            // An entry has one byte for the side, where 0 stands for 256.
            val icon = icon(buildPe(machine = machine, icons = listOf(48 to small, 0 to large, 32 to small)))!!
            val head = ByteBuffer.wrap(icon).order(ByteOrder.LITTLE_ENDIAN)
            assertEquals(listOf(0, 1, 1), listOf(0, 2, 4).map { head.getShort(it).toInt() })
            assertEquals(listOf(0, 0), listOf(6, 7).map { icon[it].toInt() })
            assertEquals(32, head.getShort(12).toInt())
            assertEquals(listOf(large.size, 22), listOf(head.getInt(14), head.getInt(18)))
            assertArrayEquals(large, icon.copyOfRange(22, icon.size))
        }
    }

    @Test
    fun findsNoneInAProgramWithoutIcons() = assertNull(icon(buildPe(imports = listOf("d3d9.dll"))))

    @Test
    fun survivesDamagedPrograms() {
        val good = buildPe(icons = listOf(32 to small, 48 to large))
        val random = Random(7)
        repeat(3_000) {
            val bytes = good.copyOf()
            repeat(1 + random.nextInt(4)) { bytes[0x400 + 0x1400 + random.nextInt(0x100)] = random.nextInt().toByte() }
            try {
                icon(bytes)
            } catch (_: IOException) {
                // Only this may come out.
            }
        }
    }

    @Test
    fun readsARealProgram() {
        val program = File("C:/Windows/explorer.exe")
        assumeTrue(program.isFile)
        val icon = Files.newByteChannel(program.toPath()).use(PeAnalyzer::icon)
        assertNotNull(icon)
    }

    @Test
    fun findsTheStrongestColor() {
        val gray = 0xFF808080.toInt()
        val red = 0xFFC02020.toInt()
        assertEquals(red, strongestColor(IntArray(100) { if (it < 10) red else gray }))
        assertNull(strongestColor(IntArray(100) { gray }))
        // What cannot be seen does not count.
        assertNull(strongestColor(IntArray(100) { 0x00FF0000 }))
    }
}
