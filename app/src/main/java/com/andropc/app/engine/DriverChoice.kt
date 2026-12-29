package com.andropc.app.engine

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

    fun write() = listOf(rows, reading, old, measured).joinToString("\n") { it.replace('\n', ' ') }

    companion object {
        /** Ways of the driver that each have an old one: memory, joined groups, joined heavy groups, steps, draws. */
        const val WAYS = "mwxsd"

        /** The questions for the chip, one after the other, each with what is already known. */
        val QUESTIONS = listOf("m", "wx", "sd")

        /** A new way may take this much longer before the old one stays: a measurement is never exact. */
        private const val SLOWER = 1.02

        /** What shows whether a way is good. Memory is behind everything. */
        private val PARTS = mapOf(
            'm' to listOf("pictures", "shadows", "textures", "rooms", "steps", "fog", "draws"),
            'w' to listOf("textures", "rooms", "steps"),
            'x' to listOf("fog"),
            's' to listOf("steps"),
            'd' to listOf("draws"),
        )

        /** What each way could spoil. */
        private val TOUCHES = listOf("steps", "fog", "textures", "rooms").let { calculated ->
            mapOf('m' to PARTS.getValue('m'), 'w' to calculated, 'x' to calculated, 's' to calculated, 'd' to listOf("draws", "pictures", "shadows"))
        }

        fun read(text: String): DriverChoice {
            val lines = text.split('\n') + listOf("", "", "", "")
            return DriverChoice(lines[0].trim(), lines[1].ifBlank { "?" }, lines[2], lines[3])
        }

        /** Which of the ways in [tried] stay the old ones after "gfxtest64.exe pace" wrote [output] about them. */
        fun compare(output: String, tried: String): String {
            val ratios = numbers(output, "new to old")
            // Without an answer nothing is known, also not whether games would run.
            if ("pace, same result=" !in output) return tried
            val wrong = Regex("""^(\w+): \d+ of \d+ bytes differ""", RegexOption.MULTILINE).findAll(output).map { it.groupValues[1] }.toSet()
            return tried.filter { way ->
                val found = PARTS.getValue(way).mapNotNull { ratios[it]?.firstOrNull() }
                found.isEmpty() || found.average() > SLOWER || TOUCHES.getValue(way).any { it in wrong }
            }
        }

        /** What a session's report tells about the test: the chip's time for each kind of work, new way and old way. */
        fun summary(output: String): String {
            val times = numbers(output, "millionths of a second")
            if (times.isEmpty()) return "no times"
            val beside = output.lineSequence().firstOrNull { it.startsWith("pace, side by side:") }?.substringAfter(':')?.trim()?.replace(' ', '/')
            return times.entries.joinToString(" ") { (name, both) -> "$name ${both.joinToString("/")}" } + " side by side ${beside ?: "?"}"
        }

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
