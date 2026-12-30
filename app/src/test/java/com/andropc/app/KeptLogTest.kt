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
        val log = KeptLog(folder.root).apply { start("phone\n\noptions\n") }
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
        val log = KeptLog(folder.root, part = 1000).apply { start("phone") }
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
        for (name in listOf("first", "second", "third")) KeptLog(folder.root, part = 50).apply {
            start("$name")
            if (name == "second") repeat(30) { add("$name $it") }
            close()
        }
        assertEquals(listOf("third"), lines("last"))
        assertEquals("second", lines("earlier").first())
        assertEquals("second 29", lines("earlier").last())
        KeptLog(folder.root).apply { start("fourth") }.close()
        assertEquals(listOf("third"), lines("earlier"))
    }

    /** Android closed the first session. In the second one the app itself starts the game three times. */
    @Test
    fun aStartByTheAppIsTheSameSession() {
        // The system closes the files of an app that is gone.
        KeptLog(folder.root).use {
            it.start("first")
            it.add("the end of the first")
        }
        val log = KeptLog(folder.root)
        assertEquals("nothing has started yet", listOf("first", "the end of the first"), lines("last"))
        for (n in 1..3) log.apply { start("way $n") }.add("line of way $n")
        assertEquals(listOf("first", "the end of the first"), lines("earlier"))
        assertEquals(listOf("way 1", "line of way 1", "==== started again by the app", "way 2", "line of way 2"), lines("last").take(5))
        assertEquals("line of way 3", lines("last").last())
    }

    /** The first start after an update comes with 200 KB from the app's own checks. */
    @Test
    fun keepsRoomForTheGame() {
        val checks = (1..20_000).joinToString("\n") { "check $it" }
        val log = KeptLog(folder.root, part = 10_000).apply { start("phone\n$checks\noptions: some\n") }
        log.add("first line of the game")
        for (i in 1..10_000) log.add("line $i")
        val first = File(folder.root, "last-1.txt").readLines()
        assertEquals("phone", first.first())
        assertEquals("first line of the game", first[first.indexOf("options: some") + 1])
        assertTrue(first.count { it.startsWith("line ") } > 700)
        assertEquals("line 10000", lines("last").last())
    }

    /** A line longer than a part, and a folder that cannot be written to, are no reason to stop a game. */
    @Test
    fun survivesWhatCannotBeWritten() {
        val log = KeptLog(folder.root, part = 100).apply { start("phone") }
        log.add("x".repeat(500))
        log.add("after")
        assertEquals("after", lines("last").last())
        val file = folder.newFile("taken")
        KeptLog(file).apply { start("phone") }.add("line")
        assertFalse(File(file, "last-1.txt").exists())
    }
}
