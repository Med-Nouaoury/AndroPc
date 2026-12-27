package com.andropc.app.plan

/** What games need from Windows. The app checks each with a small program. */
enum class Need {
    WINDOWS_32, WINDOWS_64, DIRECTX_7, DIRECTX_8, DIRECTX_9, DIRECTX_10, DIRECTX_11, DIRECTX_12, OPENGL, VULKAN,
    SOUND, VIDEO, TEXT, LIBRARIES, CONTROLLERS, DOTNET, SECURE,
}

/** Kinds of PC games by how they are made. Those of one kind need the same things, so one repair helps them all. */
enum class GameKind(vararg val needs: Need) {
    UNITY(Need.WINDOWS_64, Need.DIRECTX_11, Need.SOUND, Need.VIDEO, Need.CONTROLLERS),
    UNREAL(Need.WINDOWS_64, Need.DIRECTX_11, Need.DIRECTX_12, Need.SOUND, Need.VIDEO, Need.LIBRARIES, Need.CONTROLLERS),
    GAME_MAKER(Need.WINDOWS_32, Need.WINDOWS_64, Need.DIRECTX_9, Need.DIRECTX_11, Need.SOUND, Need.CONTROLLERS),
    NOVELS(Need.WINDOWS_32, Need.DIRECTX_9, Need.DIRECTX_11, Need.OPENGL, Need.SOUND, Need.VIDEO, Need.TEXT),
    GODOT(Need.WINDOWS_64, Need.VULKAN, Need.OPENGL, Need.SOUND, Need.CONTROLLERS),
    DOTNET(Need.WINDOWS_32, Need.DOTNET, Need.DIRECTX_9, Need.SOUND, Need.CONTROLLERS),
    STUDIO(
        Need.WINDOWS_32, Need.WINDOWS_64, Need.DIRECTX_9, Need.DIRECTX_10, Need.DIRECTX_11, Need.DIRECTX_12,
        Need.SOUND, Need.VIDEO, Need.LIBRARIES, Need.CONTROLLERS,
    ),
    OLD(Need.WINDOWS_32, Need.DIRECTX_7, Need.DIRECTX_8, Need.OPENGL, Need.SOUND, Need.VIDEO),
    STORES(Need.WINDOWS_32, Need.WINDOWS_64, Need.DOTNET, Need.SECURE, Need.TEXT),
}

/** The outcome of the last check: whether each need works. One that was not checked is left out. */
data class NeedsReport(val works: Map<Need, Boolean>) {
    /** What stops games of this [kind], or may stop them because it was not checked. */
    fun missing(kind: GameKind): List<Need> = kind.needs.filter { works[it] != true }

    val passed get() = Need.entries.all { works[it] == true }

    /** One line for each need, as [read] takes them. */
    fun write() = works.entries.joinToString("") { (need, ok) -> "${need.name}=${if (ok) "ok" else "failed"}\n" }

    /** Together with the result of another program, for example the same one for 64 bits. A need works only when both agree. */
    operator fun plus(other: NeedsReport) =
        NeedsReport((works.keys + other.works.keys).associateWith { works[it] != false && other.works[it] != false })

    companion object {
        /** The names in engine/needs/needs.cpp. */
        private val names = mapOf(
            "runtimes" to Need.LIBRARIES, "sound" to Need.SOUND, "video" to Need.VIDEO, "opengl" to Need.OPENGL,
            "directdraw" to Need.DIRECTX_7, "directx8" to Need.DIRECTX_8, "directx10" to Need.DIRECTX_10, "vulkan" to Need.VULKAN,
            "secure" to Need.SECURE, "controllers" to Need.CONTROLLERS, "text" to Need.TEXT, "dotnet" to Need.DOTNET,
        )
        private val line = Regex("""^need (\w+) (?:32|64)=(\w+).*""")

        /** Reads what the test program printed. Other programs may write into the same lines. */
        fun ofProgram(output: String) = output.lineSequence().mapNotNull { line.matchEntire(it.trim()) }.mapNotNull { match ->
            names[match.groupValues[1]]?.let { NeedsReport(mapOf(it to (match.groupValues[2] == "ok"))) }
        }.fold(NeedsReport(emptyMap()), NeedsReport::plus)

        fun read(text: String) = NeedsReport(
            text.lineSequence().mapNotNull { line ->
                val need = Need.entries.find { it.name == line.substringBefore('=') } ?: return@mapNotNull null
                need to (line.substringAfter('=').trim() == "ok")
            }.toMap(),
        )
    }
}
