package com.andropc.app.engine

import java.io.File

/**
 * What FEX has translated of 64-bit programs, for the next start: a folder for each game in [folder]. FEX reads the list of
 * all that is in a folder when a program starts, so a game should not have to read the lists of others.
 */
internal class KeptCode(private val folder: File, private val mostOfOne: Long = ONE, private val mostOfAll: Long = ALL) {
    /** The name of the folder for the game in [game]. */
    fun of(game: File): String {
        val name = "%08x".format(game.path.hashCode())
        // Also when nothing new is written: this tells which games are played.
        File(folder, name).apply { mkdirs() }.setLastModified(System.currentTimeMillis())
        return name
    }

    /** FEX keeps nothing new once a file is full, so such a game starts over. Of the others, those not played for longest go first. */
    fun trim() {
        val games = folder.listFiles().orEmpty().sortedByDescending { it.lastModified() }
        var all = 0L
        for (game in games) {
            val size = game.walk().sumOf { if (it.isFile) it.length() else 0 }
            if (size > mostOfOne * 9 / 10 || all + size > mostOfAll) game.deleteRecursively() else all += size
        }
        folder.mkdirs()
    }

    companion object {
        const val ONE = 1L shl 30
        private const val ALL = 3 * ONE
    }
}
