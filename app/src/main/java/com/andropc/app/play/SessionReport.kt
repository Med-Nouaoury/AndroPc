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
            ).joinToString("\n")
        } catch (_: IOException) {
            null
        }
    }

    private fun last(context: Context, gameId: String): File? =
        File(context.filesDir, SessionRecorder.FOLDER).listFiles { file -> file.name.endsWith("-$gameId.csv") }?.maxByOrNull { it.name }

    /** Why Android ended the app shortly after the last line of a session was written, or null when it did not. */
    private fun howItEnded(context: Context, time: Long): String? {
        val exits = context.getSystemService(ActivityManager::class.java).getHistoricalProcessExitReasons(null, 0, 10)
        val exit = exits.lastOrNull { it.timestamp in time - 5_000..time + 60_000 } ?: return null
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
    if (rows.isEmpty()) return (about + "nothing recorded").joinToString("\n")

    fun shown(value: Double?) = value?.let { "%.0f".format(Locale.ROOT, it) } ?: "-"
    fun List<Map<String, Double?>>.all(name: String) = mapNotNull { it[name] }
    fun List<Double>.mean() = if (isEmpty()) null else average()
    fun List<Map<String, Double?>>.slow() = 100.0 * count { it["pictures"]!! < SessionSpeed.ALMOST_STEADY } / size

    val step = (rows.last()["second"]!!.toInt() / 60 / MOST_ROWS + 1) * 60
    val out = StringBuilder()
    about.forEach { out.append(it).append('\n') }
    out.append("${rows.size} s of play, ${shown(rows.all("pictures").mean())} pictures, ${shown(rows.slow())}% of it below ${SessionSpeed.ALMOST_STEADY}\n")
    out.append("min pictures lowest slow% cpu chip mhz battery watts limit shading free swap graphics fetched\n")
    rows.groupBy { it["second"]!!.toInt() / step }.forEach { (part, some) ->
        val pictures = some.all("pictures")
        out.append(
            listOf(
                shown(part * step / 60.0), shown(pictures.mean()), shown(pictures.min()), shown(some.slow()), shown(some.all("cpu").mean()), shown(some.all("chip").mean()),
                shown(some.all("clock").mean()), shown(some.all("battery").maxOrNull()), some.all("watts").mean()?.let { "%.1f".format(Locale.ROOT, it) } ?: "-",
                shown(some.last()["limit"]), shown(some.last()["shading"]), shown(some.all("free").minOrNull()), shown(some.all("swap").minOrNull()),
                shown(some.all("graphics").maxOrNull()), shown(some.all("fetched").mean()),
            ).joinToString(" "),
        ).append('\n')
    }
    out.append("last seconds: pictures free swap graphics fetched\n")
    rows.takeLast(LAST_SECONDS).forEach { row ->
        out.append(listOf("pictures", "free", "swap", "graphics", "fetched").joinToString(" ", "${shown(row["second"])}: ") { shown(row[it]) }).append('\n')
    }
    return out.toString().trimEnd()
}

private const val MOST_ROWS = 25
private const val LAST_SECONDS = 12
