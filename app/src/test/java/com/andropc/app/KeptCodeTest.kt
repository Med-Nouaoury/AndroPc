package com.andropc.app

import com.andropc.app.engine.KeptCode
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class KeptCodeTest {
    @get:Rule
    val folder = TemporaryFolder()

    @Test
    fun everyGameHasItsOwnFolder() {
        val kept = KeptCode(folder.root)
        assertEquals(kept.of(File("/games/a")), kept.of(File("/games/a")))
        assertNotEquals(kept.of(File("/games/a")), kept.of(File("/games/b")))
        assertEquals(2, folder.root.list()!!.size)
    }

    @Test
    fun removesFullOnesAndThoseNotPlayedForLongest() {
        val kept = KeptCode(folder.root, mostOfOne = 1000, mostOfAll = 1500)
        fun game(name: String, size: Int, played: Long) = File(folder.root, kept.of(File(name))).also {
            File(it, "DiskCache/x").mkdirs()
            File(it, "DiskCache/x/code.foz").writeBytes(ByteArray(size))
            it.setLastModified(played)
        }
        val full = game("full", 950, 50_000)
        val now = game("now", 700, 40_000)
        val before = game("before", 700, 30_000)
        val old = game("old", 200, 20_000)
        val small = game("small", 50, 10_000)
        kept.trim()
        assertEquals(listOf(false, true, true, false, true), listOf(full, now, before, old, small).map { it.exists() })
    }
}
