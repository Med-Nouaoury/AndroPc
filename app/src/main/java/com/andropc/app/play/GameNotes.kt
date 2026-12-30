package com.andropc.app.play

import com.andropc.app.plan.LogReader
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow

/**
 * What the graphics layers and Windows complained about while a game ran, for the report of its session. Each complaint once,
 * without the time and without names of files.
 */
object Complaints {
    private const val MOST = 100
    private const val LATE = 10
    private const val LONGEST = 160
    private const val LONGEST_MESSAGE = 400

    private val said = hashSetOf<String>()
    private val waiting = ArrayDeque<String>()

    /** The newest of those that came after [MOST] others. A game that ends badly says why at the very end. */
    private val late = ArrayDeque<String>()

    /** DXVK writes "err:   text", VKD3D-Proton "err:vkd3d-proton:function: text", and Wine its own way. */
    private val matters = Regex("""(?:^|:)((?:err|fixme):vkd3d-proton:.*|err:(?:vulkan|virtual|d3d\w*|dxgi):.*|wine: Unhandled .*|wine: .* starting debugger.*|Playcrest: the graphics chip stopped.*)|^(err: .*)""")

    /** Up to a quote or the end of the line, because folders have spaces in their names. */
    private val file = Regex("""(?:\b[A-Za-z]:[\\/]|/data/|/storage/)[^"'<>|]*""")
    private val address = Regex("""\b0x[0-9a-fA-F]{5,}\b""")
    private val number = Regex("""\d+""")

    /** Looks at a [line] of the game's log. */
    fun read(line: String) {
        LogReader.messageOf(line)?.let {
            note("the game says: " + it.replace(file, "(file)").take(LONGEST_MESSAGE))
            return
        }
        // Most lines are something else, and a search is much cheaper than the expression.
        if (!line.contains("err:") && !line.contains("fixme:vkd3d") && !line.contains("wine: ") && !line.contains("Playcrest: ")) return
        val found = matters.find(line) ?: return
        val text = found.groupValues.drop(1).first { it.isNotEmpty() }.replace(file, "(file)").replace(address, "(address)").replace(Regex("\\s+"), " ").trim().take(LONGEST)
        note(text)
    }

    private fun note(text: String) {
        // The same complaint with another size or another time is the same one.
        val kind = text.replace(number, "0")
        synchronized(this) {
            if (kind in said) return
            if (said.size < MOST) {
                said += kind
                waiting += text
            } else if (late.none { it.replace(number, "0") == kind }) {
                late += text
                if (late.size > LATE) late.removeFirst()
            }
        }
    }

    /** Those that were not taken yet. The [late] ones only at the [end], because newer ones may still push them out. */
    @Synchronized
    fun take(end: Boolean = false): List<String> {
        val all = if (end) waiting + late else waiting.toList()
        waiting.clear()
        if (end) late.clear()
        return all
    }

    @Synchronized
    fun forget() {
        said.clear()
        waiting.clear()
        late.clear()
    }
}

/**
 * The last message box that the game opened. While no picture comes, the starting page shows it, because a game that asks
 * something before its first picture waits for ever if the player cannot see the question.
 */
object GameMessage {
    private val mutableText = MutableStateFlow<String?>(null)
    val text = mutableText.asStateFlow()

    fun read(line: String) {
        LogReader.messageOf(line)?.let { mutableText.value = it }
    }

    fun forget() {
        mutableText.value = null
    }
}

/**
 * Whether the graphics chip stopped working for the game: then no more pictures come, and most games end. The phone's own
 * tests of our driver are small, so a game may be the first to show that one of the new ways is not good there. Its next
 * start does without them, see [Recovery].
 */
object ChipStops {
    /** Of windows_vulkan.cpp, and of DXVK, which stops by itself when it has waited for too long. */
    private val marks = listOf("Playcrest: the graphics chip stopped", "VK_ERROR_DEVICE_LOST", "GPU likely hung")

    @Volatile
    var seen = false
        private set

    /** Looks at a [line] of the game's log. */
    fun read(line: String) {
        if (!seen && marks.any { it in line }) seen = true
    }

    fun forget() {
        seen = false
    }
}

/**
 * A chip reaches only so much of a buffer through one view, and some DirectX 12 games have larger ones. Our DirectX 12 layer
 * says so when that happens (engine/native/vkd3d.patch), and [needs] has the settings that such a game has to run with.
 *
 * Turnip has the slower ways only for the Adreno 700 series. Older chips would need them too, but cannot do them, and newer
 * ones reach everything. So for those a complaint in the log is all that happens.
 */
object LargeBuffers {
    val settings = setOf(AutoSetting.LARGE_LISTS, AutoSetting.LARGE_BUFFERS)

    private val mark = Regex("""Playcrest buffers: (raw|typed), \d+ MB, .*Adreno\D*(?:7[1-9]\d\b|X1-).* reaches """)
    private var canHelp = true

    @Volatile
    var needs = emptySet<AutoSetting>()
        private set

    /** Looks at a [line] of the game's log. */
    @Synchronized
    fun read(line: String) {
        if (!canHelp || !line.contains("Playcrest buffers: ")) return
        val kind = mark.find(line)?.groupValues?.get(1) ?: return
        needs += if (kind == "raw") AutoSetting.LARGE_BUFFERS else AutoSetting.LARGE_LISTS
    }

    /** [canHelp]: whether the driver of the next game is the one that knows the slower ways. */
    @Synchronized
    fun forget(canHelp: Boolean = true) {
        needs = emptySet()
        this.canHelp = canHelp
    }
}
