package com.andropc.app.play

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import android.content.Intent
import android.os.Build
import java.io.File
import java.io.IOException
import java.util.Locale

/**
 * The last session of a game as a short text that the player can send. So the speed of real play can be judged without a
 * cable. Nothing leaves the phone unless the player shares it.
 */
object SessionReport {
    fun exists(context: Context, gameId: String) = last(context, gameId) != null

    /** Opens Android's list of apps to send it with. */
    fun share(context: Context, gameId: String, title: String) {
        val text = of(context, gameId, title) ?: return
        val send = Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, "Playcrest: $title").putExtra(Intent.EXTRA_TEXT, text)
        context.startActivity(Intent.createChooser(send, null))
    }

    private fun of(context: Context, gameId: String, title: String): String? {
        val file = last(context, gameId) ?: return null
        return try {
            listOfNotNull(
                "Playcrest report: $title",
                "${Build.MODEL}, Android ${Build.VERSION.RELEASE}",
                howItEnded(context, file.lastModified())?.let { "Android ended the app: $it" },
                sessionTable(file.readLines()),
                before(context, gameId, file),
            ).joinToString("\n")
        } catch (_: IOException) {
            null
        }
    }

    /** The start before this one, when it was not long ago. A game that did not work the first time is best compared with itself. */
    private fun before(context: Context, gameId: String, file: File): String? {
        val earlier = sessions(context, gameId).filter { it.name < file.name }.maxByOrNull { it.name } ?: return null
        fun start(of: File) = of.name.substringBefore('-').toLongOrNull()
        val minutes = ((start(file) ?: return null) - (start(earlier) ?: return null)) / 60_000
        if (minutes > 24 * 60) return null
        val ended = howItEnded(context, earlier.lastModified())?.let { "\nAndroid ended the app: $it" }.orEmpty()
        return "the start before, $minutes minutes earlier:$ended\n${shortTable(earlier.readLines())}"
    }

    private fun sessions(context: Context, gameId: String) =
        File(context.filesDir, SessionRecorder.FOLDER).listFiles { file -> file.name.endsWith("-$gameId.csv") }.orEmpty()

    private fun last(context: Context, gameId: String): File? = sessions(context, gameId).maxByOrNull { it.name }

    /** When Android closed the game during its last session because memory ran out, or null when it did not. */
    fun closedForMemory(context: Context, gameId: String): Long? {
        val exit = last(context, gameId)?.let { endOf(context, it.lastModified()) } ?: return null
        // An app behind others is closed all the time, which says nothing about the game.
        val played = exit.importance <= ActivityManager.RunningAppProcessInfo.IMPORTANCE_FOREGROUND_SERVICE
        return exit.timestamp.takeIf { played && exit.reason == ApplicationExitInfo.REASON_LOW_MEMORY }
    }

    /** How the app ended shortly after the last line of a session was written at this [time]. Null while it still runs. */
    private fun endOf(context: Context, time: Long): ApplicationExitInfo? =
        context.getSystemService(ActivityManager::class.java).getHistoricalProcessExitReasons(null, 0, 0)
            // Only the app's own process: that of [RoomService] may end at any time.
            .lastOrNull { it.processName == context.packageName && it.timestamp in time - 5_000..time + 60_000 }

    /** Why Android ended the app, or null when it did not. */
    private fun howItEnded(context: Context, time: Long): String? {
        val exit = endOf(context, time) ?: return null
        val reason = when (exit.reason) {
            ApplicationExitInfo.REASON_LOW_MEMORY -> "low memory"
            ApplicationExitInfo.REASON_CRASH, ApplicationExitInfo.REASON_CRASH_NATIVE -> "crash"
            ApplicationExitInfo.REASON_ANR -> "no answer"
            ApplicationExitInfo.REASON_SIGNALED -> "signal ${exit.status}"
            ApplicationExitInfo.REASON_USER_REQUESTED, ApplicationExitInfo.REASON_USER_STOPPED -> "asked by the player"
            else -> "reason ${exit.reason}"
        }
        return listOfNotNull(reason, exit.description).joinToString(", ")
    }
}

/** Sums up the lines that [SessionRecorder] has written: a row for every minute, or for a few of them, and the last seconds. */
internal fun sessionTable(lines: List<String>): String {
    val about = lines.filter { it.startsWith("#") }.map { it.removePrefix("#").trim() }
    val table = lines.filterNot { it.startsWith("#") || it.isBlank() }
    val names = table.firstOrNull()?.split(',').orEmpty()
    val rows = table.drop(1).map { line -> names.zip(line.split(',').map(String::toDoubleOrNull)).toMap() }.filter { it["second"] != null && it["pictures"] != null }
    if (rows.isEmpty()) return (notes(about) + "nothing recorded").joinToString("\n")

    fun shown(value: Double?) = value?.let { "%.0f".format(Locale.ROOT, it) } ?: "-"
    fun List<Map<String, Double?>>.all(name: String) = mapNotNull { it[name] }
    fun List<Double>.mean() = if (isEmpty()) null else average()
    fun List<Map<String, Double?>>.slow(least: Int = SessionSpeed.ALMOST_STEADY) = 100.0 * count { it["pictures"]!! < least } / size

    val step = (rows.last()["second"]!!.toInt() / 60 / MOST_ROWS + 1) * 60
    val out = StringBuilder()
    notes(about).forEach { out.append(it).append('\n') }
    out.append("${rows.size} s with pictures, ${shown(rows.all("pictures").mean())} per second, ${shown(rows.slow())}% of it below ${SessionSpeed.ALMOST_STEADY}, ${shown(rows.slow(SessionSpeed.ALMOST_GOOD))}% below ${SessionSpeed.ALMOST_GOOD}\n")
    // Seconds without any picture have no row: the game stood still, or the player was in the menu or in another app. A single
    // one says nothing, because rows are a little more than a second apart.
    val still = rows.zipWithNext { a, b -> (b["second"]!! - a["second"]!!).toInt() - 1 }.filter { it > 1 }
    if (still.isNotEmpty()) out.append("no picture in ${still.sum()} s more, the longest time ${still.max()} s\n")
    // A loading screen has pictures as well.
    if (rows.all("presses").isNotEmpty()) {
        val pressed = rows.filter { (it["presses"] ?: 0.0) > 0 }
        out.append(
            if (pressed.isEmpty()) "nothing was pressed: perhaps nobody played yet\n"
            else "${shown(rows.all("presses").sum())} presses in ${pressed.size} of these seconds, from ${shown(pressed.first()["second"])} s to ${shown(pressed.last()["second"])} s\n",
        )
    }
    out.append("min pictures lowest slow% cpu chip mhz heat battery watts limit shading free swap graphics fetched own packed reserved presses read stored waits cores\n")
    rows.groupBy { it["second"]!!.toInt() / step }.forEach { (part, some) ->
        val pictures = some.all("pictures")
        out.append(
            listOf(
                shown(part * step / 60.0), shown(pictures.mean()), shown(pictures.min()), shown(some.slow()), shown(some.all("cpu").mean()), shown(some.all("chip").mean()),
                shown(some.all("clock").mean()), shown(some.all("headroom").mean()?.times(100)), shown(some.all("battery").maxOrNull()), some.all("watts").mean()?.let { "%.1f".format(Locale.ROOT, it) } ?: "-",
                shown(some.last()["limit"]), shown(some.last()["shading"]), shown(some.all("free").minOrNull()), shown(some.all("swap").minOrNull()),
                shown(some.all("graphics").maxOrNull()), shown(some.all("fetched").mean()), shown(some.all("own").maxOrNull()),
                shown(some.all("packed").maxOrNull()), shown(some.last()["reserved"]),
                some.all("presses").let { if (it.isEmpty()) "-" else shown(it.sum()) }, some.all("read").mean()?.let { "%.1f".format(Locale.ROOT, it) } ?: "-", some.all("stored").mean()?.let { "%.1f".format(Locale.ROOT, it) } ?: "-",
                shown(some.all("waits").mean()), shown(some.all("cores").minOrNull()),
            ).joinToString(" "),
        ).append('\n')
    }
    out.append("last seconds: pictures free swap graphics fetched own packed\n")
    rows.takeLast(LAST_SECONDS).forEach { row ->
        out.append(listOf("pictures", "free", "swap", "graphics", "fetched", "own", "packed").joinToString(" ", "${shown(row["second"])}: ") { shown(row[it]) }).append('\n')
    }
    return out.toString().trimEnd()
}

/** The parts of [sessionTable] that two starts of a game can be compared by. */
internal fun shortTable(lines: List<String>): String {
    val whole = sessionTable(lines).lines()
    val about = whole.first().let { line ->
        listOfNotNull(line.substringBefore(", PlayOptions"), Regex("rows=\\d+").find(line)?.value, Regex("shape=\\w+").find(line)?.value, Regex("learned \\[.*?]").find(line)?.value).joinToString(", ")
    }
    val kept = listOf("made room", "ended after", "started again", "no picture yet", "no picture in", "graphics memory", "later memory", "sleeping memory")
    val notes = whole.drop(1).filter { line -> kept.any(line::startsWith) || " s with pictures" in line }
    // Of what comes again and again, only the last.
    val short = notes.filterIndexed { i, line -> !line.contains(" memory after ") || notes.drop(i + 1).none { it.startsWith(line.substringBefore(" after ")) } }
    val rows = whole.dropWhile { !it.startsWith("min pictures") }.takeWhile { !it.startsWith("last seconds") }.take(1 + 6)
    return (listOf(about) + short + rows).joinToString("\n")
}

/** Some of these come again and again. Their start and their end tell enough. */
private fun notes(about: List<String>): List<String> {
    val kinds = listOf("no picture yet" to 1, "message" to 6, "graphics memory" to 1, "placed memory" to 1, "largest memory" to 0, "told memory" to 1, "later memory" to 1, "upload memory" to 0, "chip memory" to 0, "sleeping memory" to 1)
    val rest = about.filterNot { line -> kinds.any { (name, _) -> line.startsWith(name) } }
    return rest + kinds.flatMap { (name, first) ->
        val all = about.filter { it.startsWith(name) }
        // Long ones, of which only the end matters.
        if (first == 0) all.takeLast(2) else all.take(first) + all.drop(first).takeLast(3 * first)
    }
}

private const val MOST_ROWS = 25
private const val LAST_SECONDS = 12
