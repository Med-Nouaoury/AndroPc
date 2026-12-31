package com.andropc.app.engine

/** The file in which Wine keeps the player's part of the registry. */
object WindowsRegistry {
    private const val SECTION = "[Software\\\\Wine]"
    private const val NAME = "\"Version\"="

    /** The [text] of the file with this [version] of Windows, or with none, so that Wine takes its usual one. Null when it already is like that. */
    fun withVersion(text: String, version: String?): String? {
        val wanted = version?.let { "$NAME\"$it\"" }
        val lines = text.split("\n").toMutableList()
        // After the name comes the time of the last change.
        val start = lines.indexOfFirst { it == SECTION || it.startsWith("$SECTION ") }
        if (start < 0) return wanted?.let { text.trimEnd('\n') + "\n\n$SECTION\n$it\n" }
        val end = (start + 1 until lines.size).firstOrNull { lines[it].startsWith("[") } ?: lines.size
        val now = (start + 1 until end).filter { lines[it].startsWith(NAME) }
        if (now.map { lines[it] } == listOfNotNull(wanted)) return null
        now.reversed().forEach { lines.removeAt(it) }
        if (wanted != null) lines.add((start + 1 until lines.size).firstOrNull { !lines[it].startsWith("#") } ?: lines.size, wanted)
        return lines.joinToString("\n")
    }
}
