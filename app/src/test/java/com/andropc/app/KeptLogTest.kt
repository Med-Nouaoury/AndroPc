package com.andropc.app

import com.andropc.app.engine.KeptLog
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class KeptLogTest {
    @get:Rule val folder = TemporaryFolder()

    private fun lines(name: String) = (1..3).map { File(folder.root, "$name-$it.txt") }.filter { it.exists() }.flatMap { it.readLines() }

    /** Nothing may wait in memory: the app can be gone after any line. */
    @Test
    fun writesEveryLineAtOnce() {
        val log = KeptLog(folder.root, "phone\n\noptions\n")
        assertEquals(listOf("phone", "options"), lines("last"))
        log.add("one")
        log.add("0024:trace:loaddll:build_module Loaded L\"C:\\\\windows\\\\system32\\\\ole32.dll\" at 00006FFFFE000000: builtin")
        assertEquals(listOf("phone", "options", "one"), lines("last"))
        log.close()
        log.add("too late")
        assertEquals(3, lines("last").size)
    }

    @Test
    fun keepsTheStartAndTheEnd() {
        val log = KeptLog(folder.root, "phone", part = 1000)
        for (i in 1..10_000) log.add("line $i")
        val kept = lines("last")
        assertEquals("phone", kept.first())
        assertEquals("line 10000", kept.last())
        assertTrue(kept.size in 150..400)
        // The end is without holes, and at least one whole part.
        val end = kept.drop(150).map { it.substringAfter(' ').toInt() }
        assertEquals((end.first()..10_000).toList(), end)
        assertTrue(folder.root.listFiles()!!.all { it.length() <= 1000 })
    }

    @Test
    fun keepsTheSessionBefore() {
        for (name in listOf("first", "second", "third")) KeptLog(folder.root, name, part = 50).apply {
            if (name == "second") repeat(30) { add("$name $it") }
            close()
        }
        assertEquals(listOf("third"), lines("last"))
        assertEquals("second", lines("earlier").first())
        assertEquals("second 29", lines("earlier").last())
        KeptLog(folder.root, "fourth").close()
        assertEquals(listOf("third"), lines("earlier"))
    }

    /** A line longer than a part, and a folder that cannot be written to, are no reason to stop a game. */
    @Test
    fun survivesWhatCannotBeWritten() {
        val log = KeptLog(folder.root, "phone", part = 100)
        log.add("x".repeat(500))
        log.add("after")
        assertEquals("after", lines("last").last())
        val file = folder.newFile("taken")
        KeptLog(file, "phone").add("line")
        assertFalse(File(file, "last-1.txt").exists())
    }
}
