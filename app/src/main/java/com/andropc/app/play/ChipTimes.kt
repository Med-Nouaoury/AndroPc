package com.andropc.app.play

import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import android.util.Log
import java.io.Closeable
import java.io.File
import java.io.FileInputStream
import java.io.IOException
import java.util.Locale
import kotlin.concurrent.thread

/**
 * What the graphics chip spends its time with, summed up over many pictures. Turnip can write down when every pass of a game
 * begins and ends. That is a line for each, some 10,000 in a second, so they go through a pipe and never into a file.
 */
class ChipTimes(private val pipe: File) : Closeable {
    private val sum = ChipSum()
    private val file = run {
        pipe.delete()
        Os.mkfifo(pipe.path, OsConstants.S_IRUSR or OsConstants.S_IWUSR)
        // For writing as well, so that neither side has to wait for the other to open it, or sees an end when one program ends.
        Os.open(pipe.path, OsConstants.O_RDWR, 0)
    }
    private val reader = thread(name = "chip times") {
        try {
            FileInputStream(file).bufferedReader(Charsets.ISO_8859_1).forEachLine {
                if (it == END) throw IOException(END)
                val said = synchronized(sum) { if (sum.add(it)) sum.take(Screen.frames()) else null }
                if (said != null) ChipNotes.read("Playcrest chip:$said")
            }
        } catch (_: IOException) {
            // The end of the game.
        }
    }

    /** What the programs need to know. */
    val environment get() = mapOf("MESA_GPU_TRACES" to "print_csv", "MESA_GPU_TRACEFILE" to pipe.path)

    override fun close() {
        try {
            val end = "\n$END\n".toByteArray()
            Os.write(file, end, 0, end.size)
            reader.join(1000)
            Os.close(file)
        } catch (e: ErrnoException) {
            Log.w("AndroPC", "the pipe for the chip's times", e)
        }
        pipe.delete()
    }

    companion object {
        private const val END = "playcrest-end"

        /** Null when Android does not allow such a pipe. A game runs without it as well. */
        fun open(pipe: File): ChipTimes? = try {
            ChipTimes(pipe)
        } catch (e: ErrnoException) {
            Log.w("AndroPC", "no pipe for the chip's times", e)
            null
        }
    }
}

object ChipNotes : MemoryNotes("Playcrest chip:")

/** Sums up Turnip's lines "frame,batch,time,start_render_pass,width=1066, ..., ctx=1". */
internal class ChipSum {
    private class Work {
        var time = 0L
        var count = 0
        var draws = 0L
    }

    private class Open(val start: Long, val what: String)

    private val open = HashMap<String, Open>()
    private val works = HashMap<String, Work>()
    private var first = 0L
    private var last = 0L
    private var pictures: Int? = null

    /** Whether it is time to [take] what there is. */
    fun add(line: String): Boolean {
        val parts = line.split(',', limit = 5)
        val time = parts.getOrNull(2)?.toLongOrNull() ?: return false
        val name = parts.getOrNull(3) ?: return false
        val more = parts.getOrNull(4).orEmpty()
        val kind = name.substringAfter('_')
        if (kind !in KINDS) return false
        val key = "$kind ${more.substringAfterLast("ctx=", "")}"
        if (name.startsWith("start_")) {
            open[key] = Open(time, what(kind, more))
            if (first == 0L) first = time
            return false
        }
        val begun = open.remove(key) ?: return false
        // Two programs write at the same time now and then, and mix their lines.
        if (time !in begun.start..begun.start + MOST) return false
        val end = if (kind == "render_pass") (if (more.value("tiledRender") == "true") " tiled" else " direct") else ""
        val work = works.getOrPut(begun.what + end) { Work() }
        work.time += time - begun.start
        work.count++
        work.draws += more.value("drawCount")?.toLongOrNull() ?: 0
        last = maxOf(last, time)
        return last - first >= EVERY || works.size > MOST_WORKS
    }

    /** [shown]: how many pictures there were in all until now. */
    fun take(shown: Int): String? {
        val before = pictures
        pictures = shown
        val all = works.values.sumOf { it.time }
        val now = works.entries.sortedByDescending { it.value.time }.take(LARGEST).map { it.key to it.value }
        val span = last - first
        val kinds = works.entries.groupBy { it.key.substringBefore(' ') }.map { (kind, some) -> kind to some.sumOf { it.value.time } }.sortedByDescending { it.second }
        works.clear()
        open.clear()
        first = 0
        last = 0
        val count = shown - (before ?: return null)
        if (count <= 0 || all <= 0 || span <= 0) return null
        fun part(time: Long) = "%.1f%%".format(Locale.ROOT, 100.0 * time / all)
        return " $count pictures, %.1f ms for each, %.0f%% of the time; ".format(Locale.ROOT, all / 1e6 / count, 100.0 * all / span) +
            kinds.joinToString(" ") { (kind, time) -> "$kind ${part(time)}" } + "; " +
            now.joinToString("; ") { (what, work) ->
                "$what ${part(work.time)} " + "%.1fx".format(Locale.ROOT, work.count.toDouble() / count) + if (work.draws > 0) " ${work.draws / work.count} draws" else ""
            }
    }

    private fun what(kind: String, more: String) = when (kind) {
        "render_pass" -> "render_pass ${more.value("width")}x${more.value("height")} a${more.value("attachment_count")}"
        "compute" -> "compute ${more.value("cs_sha1")?.take(8)} ${more.value("num_groups_x")}x${more.value("num_groups_y")}x${more.value("num_groups_z")}"
        "compute_indirect" -> "compute_indirect ${more.value("cs_sha1")?.take(8)}"
        else -> kind
    }

    private fun String.value(name: String): String? {
        val at = indexOf("$name=")
        return if (at < 0) null else substring(at + name.length + 1).substringBefore(',').trim()
    }

    private companion object {
        /** Those that are not part of another one. */
        val KINDS = setOf(
            "render_pass", "compute", "compute_indirect", "blit_image", "clear_color_image", "clear_depth_stencil_image", "copy_buffer_to_image",
            "copy_image_to_buffer", "copy_image", "resolve_image", "fill_buffer", "copy_buffer", "update_buffer",
        )

        /** In nanoseconds: how long to sum up, and the longest that one of them can take. */
        const val EVERY = 60_000_000_000L
        const val MOST = 2_000_000_000L
        const val MOST_WORKS = 5000
        const val LARGEST = 14
    }
}
