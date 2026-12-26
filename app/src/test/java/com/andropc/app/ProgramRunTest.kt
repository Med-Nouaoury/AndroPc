package com.andropc.app

import com.andropc.app.engine.ProgramRun
import com.andropc.app.engine.isPlayersProgram
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ProgramRunTest {
    @Test
    fun tellsGamesFromPartsOfWindows() {
        val games = listOf(
            "running: 9 g:\\Play - GTA IV.exe, state S, 0.1 s",
            "running: 9 GTAIV.exe -windowed, state R, 9.0 s",
            "running: 9 \"G:\\Game\\GTAIV.EXE\" , state R, 9.0 s",
            "running: 9 C:\\windows\\system32\\cmd.exe /c GTAIV.exe, state S, 0.0 s",
        )
        val others = listOf(
            "running: 9 , state R, 0.41 s",
            "running: 9 /data/data/com.andropc.app/files/wine/bin/wineserver, state S, 1.5 s",
            "running: 9 C:\\windows\\system32\\services.exe, state S, 0.0 s",
            "running: 9 C:\\windows\\system32\\svchost.exe -k LocalServiceNetworkRestricted, state S, 0.0 s",
            "running: 9 C:\\windows\\system32\\explorer.exe /desktop, state S, 0.0 s",
        )
        games.forEach { assertTrue(it, isPlayersProgram(it)) }
        others.forEach { assertFalse(it, isPlayersProgram(it)) }
    }

    @Test
    fun keepsWhatALaterProgramPrints() {
        val command = if (File.separatorChar == '\\') {
            listOf("cmd", "/c", "echo first& start /b cmd /c \"ping -n 3 127.0.0.1 >nul & echo later\"")
        } else {
            listOf("sh", "-c", "echo first; (sleep 2; echo later) &")
        }
        val end = System.nanoTime() + 4_000_000_000
        val run = ProgramRun.start(command, File("."), emptyMap(), 20) { System.nanoTime() < end }
        assertEquals(0, run.exitCode)
        assertEquals(listOf("first", "later"), run.output.lines().map(String::trim).filter(String::isNotEmpty))
    }
}
