package com.andropc.app

import com.andropc.app.engine.ProgramLog
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ProgramLogTest {
    @Test
    fun keepsShortOutputWhole() {
        val log = ProgramLog()
        listOf("one", "", "three").forEach(log::add)
        assertEquals("one\n\nthree\n", log.toString())
    }

    @Test
    fun keepsStartAndEndOfLongOutput() {
        val log = ProgramLog(half = 100)
        repeat(1000) { log.add("line $it") }
        val lines = log.toString().trim().lines()
        assertEquals("line 0", lines.first())
        assertEquals("line 999", lines.last())
        val left = lines.single { it.startsWith("...") }.split(' ')[1].toInt()
        assertEquals(1000, lines.size - 1 + left)
        assertTrue(log.toString().length < 300)
    }

    @Test
    fun leavesOutWinesOwn64BitLibraries() {
        val log = ProgramLog()
        val game = """123.456:0124:0128:trace:loaddll:build_module Loaded L"C:\\windows\\system32\\mmdevapi.dll" at 7A5D0000: builtin"""
        log.add("""123.456:0020:0024:trace:loaddll:build_module Loaded L"C:\\windows\\system32\\sechost.dll" at 00006FFFFF5D0000: builtin""")
        log.add(game)
        assertEquals("$game\n", log.toString())
    }
}
