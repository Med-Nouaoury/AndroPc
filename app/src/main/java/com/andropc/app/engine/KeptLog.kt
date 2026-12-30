package com.andropc.app.engine

import java.io.Closeable
import java.io.File
import java.io.FileOutputStream
import java.io.IOException

/**
 * Writes what a game prints into files while it runs. When Android closes the app, or the phone runs empty, the log in the
 * app's memory is gone, and those are the sessions whose log matters most.
 *
 * It keeps the start and the end, in three files of up to [part] bytes: the first one, and the last two. The files of the
 * session before stay as well, because a player often starts the game again before looking. When the app itself starts a game
 * again in another way, that is still the same session.
 */
class KeptLog(private val folder: File, private val part: Int = 128 * 1024) : Closeable {
    private var started = false
    private var out: FileOutputStream? = null
    private var number = 1
    private var room = part

    /** The game starts, or starts again. [about] says how. */
    @Synchronized
    fun start(about: String) {
        if (started) add("==== started again by the app") else open()
        started = true
        // After an update it has the output of all the app's own checks, which would fill the first file.
        val short = if (about.length <= part / 8) about else about.take(part / 32) + "\n...\n" + about.takeLast(part / 16)
        short.lineSequence().filter { it.isNotEmpty() }.forEach(::add)
    }

    private fun open() {
        try {
            folder.mkdirs()
            for (n in 1..3) {
                val last = File(folder, "$LAST-$n.txt")
                val earlier = File(folder, "$EARLIER-$n.txt")
                earlier.delete()
                last.renameTo(earlier)
            }
            out = FileOutputStream(File(folder, "$LAST-1.txt"))
        } catch (_: IOException) {
            close()
        }
    }

    /** Without a buffer, because nobody would empty it when the app is closed. */
    @Synchronized
    fun add(line: String) {
        if (out == null || ProgramLog.isNoise(line)) return
        val bytes = "$line\n".toByteArray()
        try {
            if (bytes.size > room) next()
            out?.write(bytes)
            room -= bytes.size
        } catch (_: IOException) {
            // The phone is full. The game matters more than its log.
            close()
        }
    }

    private fun next() {
        out?.close()
        out = null
        if (number == 3) {
            File(folder, "$LAST-2.txt").delete()
            File(folder, "$LAST-3.txt").renameTo(File(folder, "$LAST-2.txt"))
        } else {
            number++
        }
        out = FileOutputStream(File(folder, "$LAST-$number.txt"))
        room = part
    }

    @Synchronized
    override fun close() {
        try {
            out?.close()
        } catch (_: IOException) {
        }
        out = null
    }

    companion object {
        /** In the app's own folder, so that no other app can read it. */
        const val FOLDER = "logs"
        private const val LAST = "last"
        private const val EARLIER = "earlier"
    }
}
