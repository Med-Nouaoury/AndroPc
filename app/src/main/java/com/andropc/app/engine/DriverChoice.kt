package com.andropc.app.engine

import kotlin.math.exp
import kotlin.math.ln

/**
 * What the app's own graphics driver does on this phone, found out by tests that the app runs before the first game after an
 * update. [rows] is how short the rows of small textures may be and [reading] what that costs, see engine/gfxtest64/textures.cpp.
 * [old] has the letters of the ways that stay those of the original driver, see engine/turnip.py. [measured] is for the
 * report of a session: only from there can the app's makers know how fast a phone does what.
 */
data class DriverChoice(val rows: String, val reading: String = "?", val old: String = "", val measured: String = "") {
    /** One line, because it stands in the first line of a session's recording. */
    fun describe() = "own, rows of $rows bytes, reading them takes $reading, old ways: ${old.ifEmpty { "none" }}" +
        if (measured.isEmpty()) "" else ", $measured"

    /** Whether it does anything in another way than the original driver, besides how it keeps small textures. */
    val hasNewWays get() = WAYS.any { it !in old }

    fun write() = listOf(rows, reading, old, measured).joinToString("\n") { it.replace('\n', ' ') }

    companion object {
        /** Ways of the driver that each have an old one: large pages, joined groups, skipping what is hidden, [LATER], [FEWER]. */
        const val WAYS = "pwhlf"

        /**
         * Memory that a DirectX 12 game only writes to, and lists of its textures, come piece by piece when the game touches them,
         * see engine/later.h. That is not about speed, so it is used wherever its own test passes.
         */
        const val LATER = 'l'

        /** A texture of a DirectX 12 game can do without its largest sizes, for which it then takes no memory. Used wherever its own test passes. */
        const val FEWER = 'f'

        /**
         * The questions for the chip, one after the other, each with what is already known. Ways that change nothing for each
         * other's parts are measured together. Large pages are not asked about any more: two tests on an Adreno 750 found them
         * slower, and the question took 25 seconds of the player's first start (docs/ARCHITECTURE.md).
         */
        val QUESTIONS = listOf("wh")

        /**
         * A new way has to be this much faster on average, and faster both times it was measured. Two devices that do the same
         * in the same way differ by some percent already, because their memory lies elsewhere.
         */
        private const val FASTER = 0.985

        /** What shows whether a way is good, as far as it can change it. */
        private val PARTS = mapOf(
            'p' to listOf("pictures", "shadows", "atlas", "textures", "rooms", "near", "scattered"),
            'w' to listOf("textures", "rooms", "steps", "whole"),
            'h' to listOf("hidden"),
        )

        /** Why a test called [name] did not pass, in a few words for the report. */
        fun failure(name: String, run: ProgramRun): String {
            val end = if (run.exitCode == null) "stopped after ${run.milliseconds / 1000} s" else "exit code ${run.exitCode}"
            val last = run.output.lineSequence().lastOrNull { ("=failed" in it || " differ" in it || "different=" in it) && it.trim() != "result=failed" }
            return listOfNotNull("$name: $end", last?.trim()?.take(80)).joinToString(", ")
        }

        fun read(text: String): DriverChoice {
            val lines = text.split('\n') + listOf("", "", "", "")
            return DriverChoice(lines[0].trim(), lines[1].ifBlank { "?" }, lines[2], lines[3])
        }

        /** Which of the ways in [tried] stay the old ones after "gfxtest64.exe pace" wrote [output] about them. */
        fun compare(output: String, tried: String): String {
            // Without an answer nothing is known, also not whether games would run. And both ways have to draw the same.
            if ("pace, same result=ok" !in output) return tried
            val ratios = numbers(output, "new to old")
            return tried.filterNot { way ->
                val found = PARTS.getValue(way).mapNotNull { part -> ratios[part]?.takeIf { it.size == 2 } }
                val times = (0..1).map { time -> exp(found.map { ln(it[time]) }.average()) }
                found.isNotEmpty() && times.all { it < 1 } && times.average() <= FASTER
            }
        }

        /**
         * What a session's report tells about the test: for each kind of work the chip's time the new way, the old way, and how
         * long the new one took of the old one's time, measured twice. Or how the test ended when it did not measure anything.
         */
        fun summary(output: String): String {
            val times = numbers(output, "millionths of a second")
            if (times.isEmpty()) return "no times, " + (output.lineSequence().lastOrNull { '=' in it }?.trim()?.take(80) ?: "no answer")
            val ratios = numbers(output, "new to old")
            val wrong = Regex("""^(\w+): \d+ of \d+ bytes differ""", RegexOption.MULTILINE).findAll(output).map { it.groupValues[1] }.toSet()
            return times.entries.joinToString(" ") { (name, both) -> (both + ratios[name].orEmpty()).joinToString("/", "$name ") } +
                if (wrong.isEmpty()) "" else ", different: ${wrong.joinToString(" ")}"
        }

        /** How much "gfxtest64.exe later" took, in MB: of 256 MB empty, two thirds used and full, and of a list with a million entries. Then how long a first touch takes, usually and at most. */
        fun saved(output: String): String {
            val takes = listOf("256 MB to write", "a list of a million").map { name ->
                output.lineSequence().firstOrNull { it.startsWith("$name: takes") }?.let { line -> Regex("""(-?\d+) MB""").findAll(line.substringAfter("takes")).joinToString("/") { it.groupValues[1] } } ?: "?"
            }
            val touch = Regex("""^the first touch: takes (\d+) us, the slowest (\d+)""", RegexOption.MULTILINE).find(output)?.destructured?.let { (usual, slowest) -> "$usual/$slowest us" } ?: "?"
            return "later: ${takes[0]} list ${takes[1]} touch $touch"
        }

        /** How much "gfxtest64.exe fewer" took for its textures, in MB, and how much they would take as a whole. */
        fun fewer(output: String) = "fewer: " +
            (Regex("^textures: ([0-9.]+) MB by what DirectX says, ([0-9.]+) MB taken", RegexOption.MULTILINE).find(output)?.destructured?.let { (whole, taken) -> "$taken/$whole" } ?: "?")

        /** In which part "gfxtest64.exe pace alone" stopped when it did not reach its end, or null when it did not get to the first. */
        fun lastPart(output: String) = Regex("""^alone, (?:(?:first|now) )?(\w+)""", RegexOption.MULTILINE).findAll(output).lastOrNull()?.groupValues?.get(1)

        /** Reads "pace, TITLE: name 1.0 2.0 other 3.0 4.0". */
        private fun numbers(output: String, title: String): Map<String, List<Double>> {
            val words = output.lineSequence().firstOrNull { it.startsWith("pace, $title:") }?.substringAfter(':')?.trim()?.split(' ').orEmpty()
            val all = linkedMapOf<String, MutableList<Double>>()
            var last: MutableList<Double>? = null
            for (word in words) {
                val number = word.toDoubleOrNull()
                if (number == null) last = all.getOrPut(word) { mutableListOf() } else last?.add(number)
            }
            return all.filterValues { it.isNotEmpty() }
        }
    }
}
