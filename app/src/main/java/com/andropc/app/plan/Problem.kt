package com.andropc.app.plan

import com.andropc.app.library.GameScanner

/** Why a program ended, as far as its log tells. */
sealed interface Problem {
    /** Neither the game nor Windows has libraries with these names. */
    data class MissingLibraries(val names: Set<String>) : Problem

    /** Our Windows only has the name of this function. */
    data class MissingFunction(val name: String) : Problem

    /** The graphics layer found no way to draw. */
    data class NoGraphics(val directX12: Boolean) : Problem

    /** The program itself did not accept the graphics card or the screen, and said so in a window. */
    data object Refused : Problem

    data class Crash(val program: String?) : Problem
}

/** [message] is the last one that the program showed in a window of its own. */
data class LogFindings(val problem: Problem?, val message: String?)

/** Finds the reason in what Wine, the graphics layers and the game itself write. The same for every game. */
object LogReader {
    /** With the time, the process and the thread in front, as WINEDEBUG in Windows.kt asks for. */
    private val origin = Regex("""^(?:[\d.]+:)?([0-9a-f]{4}):([0-9a-f]{4}):""")
    private val program = Regex("""Loaded L"[^"]*?([^"\\]+\.exe)" at """, RegexOption.IGNORE_CASE)

    private val notFound = Regex("""Library (?:L")?([^"\s]+)"? \(which is needed by .*\) not found""")
    private val notStarted = Regex("""Importing dlls for L"[^"]*\.exe" failed""", RegexOption.IGNORE_CASE)
    private val noFunction = Regex("""to unimplemented function (\S+), aborting""")
    /** Also for a program that gives up by itself ("Assertion failed"), and for threads that wait for each other for ever. */
    private val unhandled = Regex("""^wine: (?:(?:Unhandled|Unimplemented) .*\(thread ([0-9a-f]+)\)|.*\(thread ([0-9a-f]+)\), starting debugger)""")
    private val unhandledHere = Regex(""":err:seh:.*Unhandled exception code""")

    private val noDxvk = Regex("""^err: .*(No adapters found|No default adapter|Failed to (create Vulkan device|initialize DXVK|create .*Vulkan instance))""")
    private val noVkd3d = Regex("""Failed to create (vkd3d instance|Vulkan instance|Vulkan device|instance), [hv]r """)

    private val messageBox = Regex(""":trace:msgbox:MSGBOX_OnInit L"(.*?)"(?:\.\.\.)?$""")

    /** Many games catch their own crash and tell the player about it. */
    private val crashWords = Regex("""access.violation|exited unexpectedly|crash|fatal error|unhandled exception|stopped working""", RegexOption.IGNORE_CASE)

    /**
     * What games write about when they do not accept the card or the screen. "Graphi" and "grafi" are in the word for it in
     * most languages that games come in.
     */
    private val graphicsWords = Regex(
        """\bgr[aá](?:ph|f)i|video card|\bgpu\b|direct ?(?:x|3d)\b|\bd3d|\bdxgi|\bmonitor\b|(?:screen|display|minimum|supported) resolution|video memory|\bvram\b""", RegexOption.IGNORE_CASE,
    )

    /** The text of a message box that a program opens, if [line] is about one. Wine cuts it after about 300 letters. */
    fun messageOf(line: String): String? =
        if (!line.contains("MSGBOX_OnInit")) null else messageBox.find(line)?.let { plain(it.groupValues[1]) }?.takeIf(String::isNotEmpty)

    fun read(log: String): LogFindings {
        val programs = mutableMapOf<String, String>()
        val processes = mutableMapOf<String, String>()
        val missing = linkedSetOf<String>()
        var function: String? = null
        var graphics: Problem.NoGraphics? = null
        var crash: Problem.Crash? = null
        var refused = false
        var failed = false
        var message: String? = null

        fun crashed(process: String?) {
            val name = programs[process]
            // They watch the game and may fail without harming it.
            if (name == null || !GameScanner.isHelper(name)) crash = Problem.Crash(name ?: crash?.program)
        }

        for (line in log.lineSequence()) {
            val process = origin.find(line)?.destructured?.let { (process, thread) -> process.also { processes[thread] = it } }
            program.find(line)?.let { if (process != null) programs[process] = it.groupValues[1] }
            notFound.find(line)?.let { missing += it.groupValues[1].lowercase() }
            if (notStarted.containsMatchIn(line)) failed = true
            noFunction.find(line)?.let { function = it.groupValues[1] }
            unhandled.find(line)?.let { crashed(processes[it.groupValues.drop(1).first(String::isNotEmpty).padStart(4, '0')]) }
            if (unhandledHere.containsMatchIn(line)) crashed(process)
            if (noDxvk.containsMatchIn(line)) graphics = Problem.NoGraphics(directX12 = false)
            if (noVkd3d.containsMatchIn(line)) graphics = Problem.NoGraphics(directX12 = true)
            messageBox.find(line)?.let {
                val text = plain(it.groupValues[1])
                message = text
                if (crashWords.containsMatchIn(text)) crashed(process)
                // A later question about something else shows that the game went on.
                refused = graphicsWords.containsMatchIn(text) && programs[process]?.let(GameScanner::isHelper) != true
            }
        }
        // A library that only a part of the game wants may be missing while the game runs well.
        val stopped = failed || crash != null || message != null
        val problem = when {
            missing.isNotEmpty() && stopped -> Problem.MissingLibraries(missing)
            function != null && crash != null -> Problem.MissingFunction(function!!)
            graphics != null -> graphics
            crash != null -> crash
            refused -> Problem.Refused
            else -> null
        }
        return LogFindings(problem, message)
    }

    private val escaped = Regex("""\\(?:([0-9a-f]{4})|(.))""")

    /** Wine writes line ends as \n and letters outside ASCII with four digits. */
    private fun plain(text: String) = escaped.replace(text) {
        val (code, letter) = it.destructured
        when {
            code.isNotEmpty() -> code.toInt(16).toChar().toString()
            letter == "n" || letter == "r" || letter == "t" -> " "
            else -> letter
        }
    }.replace(Regex(" {2,}"), " ").trim()
}
