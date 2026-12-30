package com.andropc.app

import com.andropc.app.engine.AddedFiles
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class AddedFilesTest {
    @get:Rule
    val folder = TemporaryFolder()

    private val windows get() = File(folder.root, "windows")

    private fun file(name: String, text: String = name) = File(windows, name).apply { parentFile?.mkdirs(); writeText(text) }

    private fun added() = AddedFiles(windows, File(folder.root, "list")) { File(folder.root, "wine/${it.substringAfter('/')}") }

    @Test
    fun removesWhatAnUpdateNoLongerHas() {
        val names = listOf("system32/a.dll", "system32/b.dll", "system32/c.dll", "syswow64/a.dll")
        names.forEach(::file)
        File(folder.root, "wine").mkdirs()
        File(folder.root, "wine/c.dll").writeText("Wine's own")
        val foreign = file("system32/game.dll")
        added().update(names.toSet())
        assertTrue(names.all { File(windows, it).exists() })
        added().update(setOf("system32/a.dll"))
        assertEquals(setOf("a.dll", "c.dll", "game.dll"), File(windows, "system32").list()!!.toSet())
        assertEquals("Wine's own", File(windows, "system32/c.dll").readText())
        assertFalse(File(windows, "syswow64/a.dll").exists())
        assertEquals("system32/game.dll", foreign.readText())
    }

    @Test
    fun findsTheOldTrialOnlyWhereItIsOurs() {
        val ours = file("system32/nvapi64.dll", "MZ\u0000\u0001 nvapi: no %08x\n")
        val foreign = file("syswow64/nvapi.dll", "MZ of someone else")
        added().update(setOf("system32/a.dll"))
        assertFalse(ours.exists())
        assertTrue(foreign.exists())
    }
}
