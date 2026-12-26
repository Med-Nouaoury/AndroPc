package com.andropc.app

import com.andropc.app.pe.CpuArch
import com.andropc.app.pe.PeAnalyzer
import com.andropc.app.pe.PeInfo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.file.Files
import kotlin.random.Random

class PeAnalyzerTest {
    private fun analyze(bytes: ByteArray): PeInfo {
        val file = Files.createTempFile("andropc", ".exe")
        try {
            Files.write(file, bytes)
            return Files.newByteChannel(file).use(PeAnalyzer::analyze)
        } finally {
            Files.delete(file)
        }
    }

    @Test
    fun readsImportsOf64BitProgram() {
        val info = analyze(buildPe(imports = listOf("KERNEL32.dll", "d3d11.dll")))
        assertEquals(CpuArch.X86_64, info.arch)
        assertEquals(setOf("kernel32.dll", "d3d11.dll"), info.imports)
        assertFalse(info.isDotNet)
    }

    @Test
    fun readsImportsOf32BitProgram() {
        val info = analyze(buildPe(imports = listOf("d3d9.dll"), machine = 0x014C, dotNet = true))
        assertEquals(CpuArch.X86, info.arch)
        assertEquals(setOf("d3d9.dll"), info.imports)
        assertTrue(info.isDotNet)
    }

    @Test
    fun readsBothKindsOfDelayImports() {
        for (addresses in listOf(false, true)) {
            for (machine in listOf(0x014C, 0x8664)) {
                val pe = buildPe(listOf("a.dll"), listOf("D3D12.dll"), machine, addresses)
                assertEquals(setOf("a.dll", "d3d12.dll"), analyze(pe).imports)
            }
        }
    }

    @Test
    fun rejectsFilesThatAreNotPrograms() {
        assertThrows(IOException::class.java) { analyze(ByteArray(0)) }
        assertThrows(IOException::class.java) { analyze(ByteArray(4096)) }
        assertThrows(IOException::class.java) { analyze(buildPe().copyOf(200)) }
    }

    @Test
    fun damagedFilesOnlyFailWithIOException() {
        val random = Random(7)
        val good = buildPe(listOf("d3d11.dll"), listOf("d3d12.dll"))
        repeat(400) {
            val bad = good.copyOf()
            repeat(12) { bad[random.nextInt(0x500)] = random.nextInt().toByte() }
            bad[0] = 'M'.code.toByte()
            bad[1] = 'Z'.code.toByte()
            try {
                analyze(bad)
            } catch (_: IOException) {
            }
        }
    }

    @Test
    fun readsRealWindowsPrograms() {
        val x64 = File("C:/Windows/System32/dxdiag.exe")
        val x86 = File("C:/Windows/SysWOW64/dxdiag.exe")
        assumeTrue(x64.exists() && x86.exists())
        val info64 = RandomAccessFile(x64, "r").use { PeAnalyzer.analyze(it.channel) }
        val info32 = RandomAccessFile(x86, "r").use { PeAnalyzer.analyze(it.channel) }
        assertEquals(CpuArch.X86_64, info64.arch)
        assertEquals(CpuArch.X86, info32.arch)
        assertTrue("user32.dll" in info64.imports)
        assertTrue("user32.dll" in info32.imports)
    }
}
