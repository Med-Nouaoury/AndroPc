package com.andropc.app.play

/**
 * What the graphics layers and Windows complained about while a game ran, for the report of its session. Each complaint once,
 * without the time and without names of files.
 */
object Complaints {
    private const val MOST = 100
    private const val LONGEST = 160

    private val said = linkedSetOf<String>()
    private val waiting = ArrayDeque<String>()

    /** DXVK writes "err:   text", VKD3D-Proton "err:vkd3d-proton:function: text", and Wine its own way. */
    private val matters = Regex("""(?:^|:)((?:err|fixme):vkd3d-proton:.*|err:(?:vulkan|virtual|d3d\w*|dxgi):.*|wine: Unhandled .*)|^(err: .*)""")

    /** Up to a quote or the end of the line, because folders have spaces in their names. */
    private val file = Regex("""(?:\b[A-Za-z]:[\\/]|/data/|/storage/)[^"'<>|]*""")
    private val address = Regex("""\b0x[0-9a-fA-F]{5,}\b""")

    /** Looks at a [line] of the game's log. */
    fun read(line: String) {
        // Most lines are something else, and a search is much cheaper than the expression.
        if (!line.contains("err:") && !line.contains("fixme:vkd3d") && !line.contains("wine: Unhandled")) return
        val found = matters.find(line) ?: return
        val text = found.groupValues.drop(1).first { it.isNotEmpty() }.replace(file, "(file)").replace(address, "(address)").replace(Regex("\\s+"), " ").trim().take(LONGEST)
        synchronized(this) {
            if (said.size < MOST && said.add(text)) waiting += text
        }
    }

    /** Those that were not taken yet. */
    @Synchronized
    fun take(): List<String> = waiting.toList().also { waiting.clear() }

    @Synchronized
    fun forget() {
        said.clear()
        waiting.clear()
    }
}

/**
 * A chip reaches only so much of a buffer through one view, and some DirectX 12 games have larger ones. Our DirectX 12 layer
 * says so when that happens (engine/native/vkd3d.patch), and [needs] has the settings that such a game has to run with.
 */
object LargeBuffers {
    private const val MARK = "Playcrest buffers: "

    @Volatile
    var needs = emptySet<AutoSetting>()
        private set

    /** Looks at a [line] of the game's log. */
    @Synchronized
    fun read(line: String) {
        if (!line.contains(MARK)) return
        when (line.substringAfter(MARK).substringBefore(',')) {
            "raw" -> needs += AutoSetting.LARGE_BUFFERS
            "typed" -> needs += AutoSetting.LARGE_LISTS
        }
    }

    @Synchronized
    fun forget() {
        needs = emptySet()
    }
}
