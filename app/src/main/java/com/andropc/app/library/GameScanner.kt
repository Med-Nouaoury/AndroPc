package com.andropc.app.library

import com.andropc.app.pe.CpuArch
import com.andropc.app.pe.PeAnalyzer
import com.andropc.app.pe.PeInfo
import java.io.IOException
import java.nio.channels.SeekableByteChannel

/** A file or folder of a game, so the scanner works the same on Android documents and plain files. */
interface FileNode {
    val name: String
    val isDirectory: Boolean
    val size: Long
    fun children(): List<FileNode>
    fun <T> read(block: (SeekableByteChannel) -> T): T

    /** The file at [path], with / between the names, or null. */
    fun find(path: String): FileNode? =
        path.split('/').fold(this as FileNode?) { node, name -> node?.children()?.firstOrNull { it.name == name } }
}

enum class GraphicsApi { DIRECTDRAW, D3D8, D3D9, D3D10, D3D11, D3D12, OPENGL, VULKAN }

/** What games are made with. The graphics are what most games of an engine use, for when the files do not tell. */
enum class GameEngine(val usually: GraphicsApi?) {
    UNITY(GraphicsApi.D3D11),
    UNREAL(GraphicsApi.D3D11),
    GAME_MAKER(GraphicsApi.D3D11),
    /** XP, VX and VX Ace. */
    RPG_MAKER(null),
    /** MV and MZ, whose games are pages in a small browser. */
    RPG_MAKER_MV(GraphicsApi.D3D11),
    RENPY(GraphicsApi.D3D11),
    GODOT(GraphicsApi.VULKAN),
    /** Also FNA and MonoGame, which took its place. */
    XNA(GraphicsApi.D3D11),
}

enum class AntiCheat { EASY_ANTI_CHEAT, BATTLEYE }

data class GameScan(
    val executable: String,
    val executables: List<String>,
    val arch: CpuArch,
    val apis: Set<GraphicsApi>,
    /** True when [apis] comes from the engine's usual choice, not from the files. */
    val apisGuessed: Boolean,
    val engine: GameEngine?,
    val antiCheat: Set<AntiCheat>,
    val isDotNet: Boolean,
    /** The size of all files. Null in libraries from before 0.8.0. */
    val bytes: Long? = null,
)

object GameScanner {
    private const val MAX_DEPTH = 5
    private const val MAX_FILES = 20_000

    private class Entry(val path: String, val node: FileNode, val siblings: List<FileNode>) {
        val depth get() = path.count { it == '/' }
    }

    /** Null when the folder has no readable Windows program. [preferred] is an executable the user chose. */
    fun scan(root: FileNode, preferred: String? = null): GameScan? {
        val entries = mutableListOf<Entry>()
        val folders = mutableSetOf<String>()
        var seen = 0
        var bytes = 0L
        val queue = ArrayDeque<Triple<FileNode, String, Int>>()
        queue += Triple(root, "", 0)
        while (queue.isNotEmpty() && seen < MAX_FILES) {
            val (folder, prefix, depth) = queue.removeFirst()
            val children = folder.children()
            seen += children.size
            for (child in children) {
                if (child.isDirectory) {
                    folders += child.name.lowercase()
                    if (depth < MAX_DEPTH) queue += Triple(child, "$prefix${child.name}/", depth + 1)
                } else {
                    bytes += child.size
                    if (child.name.endsWith(".exe", ignoreCase = true)) entries += Entry(prefix + child.name, child, children)
                }
            }
        }

        val ranked = entries.sortedWith(ranking(root.name))
        val ordered = ranked.filter { it.path == preferred } + ranked.filter { it.path != preferred }
        for (entry in ordered) {
            val info = analyze(entry.node) ?: continue
            return describe(entry, info, ranked.map { it.path }, folders).copy(bytes = bytes)
        }
        return null
    }

    private fun describe(entry: Entry, info: PeInfo, all: List<String>, folders: Set<String>): GameScan {
        val engine = engineOf(entry, info, folders)
        var apis = apisOf(info.imports)
        if (apis.isEmpty()) {
            apis = entry.siblings
                .filter { it.name.endsWith(".dll", ignoreCase = true) && !isSystemLayer(it.name) }
                .take(100)
                .flatMapTo(sortedSetOf()) { dll -> analyze(dll)?.let { apisOf(it.imports) }.orEmpty() }
        }
        val usual = engine?.usually
        val guessed = apis.isEmpty() && usual != null
        if (guessed) apis = setOf(usual!!)
        return GameScan(
            executable = entry.path,
            executables = all,
            arch = info.arch,
            apis = apis,
            apisGuessed = guessed,
            engine = engine,
            antiCheat = buildSet {
                if ("easyanticheat" in folders || "easyanticheat_eos" in folders) add(AntiCheat.EASY_ANTI_CHEAT)
                if ("battleye" in folders) add(AntiCheat.BATTLEYE)
            },
            isDotNet = info.isDotNet,
        )
    }

    /** Every engine leaves files of its own beside the program. */
    private fun engineOf(entry: Entry, info: PeInfo, folders: Set<String>): GameEngine? {
        val here = entry.siblings.associateBy { it.name.lowercase() }
        val program = entry.node.name.dropLast(4).lowercase()
        fun inside(folder: String) = here[folder]?.takeIf { it.isDirectory }?.children().orEmpty()
        fun isRgss(name: String) = name.startsWith("rgss") && name.endsWith(".dll") || Regex("""\.rgss(ad|2a|3a)$""") in name
        fun isXna(name: String) =
            name == "fna.dll" || name == "monogame.framework.dll" || name.startsWith("microsoft.xna.framework") && name.endsWith(".dll")
        val scripts by lazy { (inside("js") + inside("www").filter { it.name == "js" }.flatMap { it.children() }).map { it.name.lowercase() } }
        return when {
            "unityplayer.dll" in here || "${program}_data" in here -> GameEngine.UNITY
            // The folders are those of Unreal Engine 3.
            isUnrealShipping(entry.node.name) || "cookedpc" in folders || "cookedpcconsole" in folders -> GameEngine.UNREAL
            "data.win" in here -> GameEngine.GAME_MAKER
            here["renpy"]?.isDirectory == true -> GameEngine.RENPY
            "$program.pck" in here -> GameEngine.GODOT
            here.keys.any(::isRgss) || inside("system").any { isRgss(it.name.lowercase()) } -> GameEngine.RPG_MAKER
            "rpg_core.js" in scripts || "rmmz_core.js" in scripts -> GameEngine.RPG_MAKER_MV
            here.keys.any(::isXna) || info.isDotNet && hasXnaContent(inside("content")) -> GameEngine.XNA
            else -> null
        }
    }

    /** Pictures and sounds in XNA's own format. Its library itself belongs to Windows and is not beside the game. */
    private fun hasXnaContent(content: List<FileNode>) =
        (content.asSequence() + content.asSequence().filter { it.isDirectory }.take(20).flatMap { it.children() })
            .any { it.name.endsWith(".xnb", ignoreCase = true) }

    private fun analyze(node: FileNode): PeInfo? =
        try {
            node.read(PeAnalyzer::analyze)
        } catch (_: IOException) {
            null
        }

    internal fun apisOf(imports: Set<String>): Set<GraphicsApi> = imports.mapNotNullTo(sortedSetOf()) {
        when {
            it == "ddraw.dll" -> GraphicsApi.DIRECTDRAW
            it == "d3d8.dll" -> GraphicsApi.D3D8
            it == "d3d9.dll" || it.startsWith("d3dx9_") -> GraphicsApi.D3D9
            it == "d3d10.dll" || it == "d3d10_1.dll" || it.startsWith("d3dx10_") -> GraphicsApi.D3D10
            it == "d3d11.dll" || it.startsWith("d3dx11_") -> GraphicsApi.D3D11
            it == "d3d12.dll" -> GraphicsApi.D3D12
            it == "opengl32.dll" -> GraphicsApi.OPENGL
            it == "vulkan-1.dll" -> GraphicsApi.VULKAN
            else -> null
        }
    }

    /** Graphics wrappers and store overlays import many APIs the game itself never uses. */
    private fun isSystemLayer(name: String): Boolean {
        val n = name.lowercase()
        return n.startsWith("d3d") || n.startsWith("dxgi") || n.startsWith("steam_api") ||
            n.startsWith("galaxy") || n.startsWith("eossdk") || n.startsWith("discord")
    }

    internal fun isUnrealShipping(name: String) = name.contains("-shipping", ignoreCase = true)

    private val helperWords = listOf(
        "unins", "setup", "install", "redist", "crash", "report", "dxwebsetup", "dotnet",
        "easyanticheat", "battleye", "beservice", "updater", "patcher", "cefprocess", "helper", "handler", "autorun",
        // Sentry's programs that report crashes, as several studios name them.
        "crs-",
    )

    /** Those that install something other than the game. */
    private val otherSetups = listOf("unins", "redist", "dxsetup", "dxwebsetup", "directx", "dotnet", "easyanticheat", "battleye", "physx", "openal")

    /** The setup program in a folder that has no installed game, or null. */
    fun setupIn(scan: GameScan): String? {
        if (!scan.executables.all(::isHelper)) return null
        return scan.executables.filter { path ->
            val lower = path.lowercase()
            ("setup" in lower.substringAfterLast('/') || "install" in lower.substringAfterLast('/')) && otherSetups.none { it in lower }
        }.minByOrNull { path -> path.count { it == '/' } }
    }

    /** Installers, crash reporters and the like. */
    internal fun isHelper(path: String): Boolean {
        val lower = path.lowercase()
        return helperWords.any { it in lower }
    }

    private fun simplify(text: String) = text.lowercase().filter { it.isLetterOrDigit() }

    private fun ranking(folderName: String): Comparator<Entry> {
        val folder = simplify(folderName)
        return compareBy<Entry> { isHelper(it.path) }
            .thenBy { !isUnrealShipping(it.node.name) }
            .thenBy { it.node.name.contains("launcher", ignoreCase = true) }
            .thenBy { simplify(it.node.name.dropLast(4)) != folder }
            .thenBy { it.depth }
            .thenByDescending { it.node.size }
            .thenBy { it.path }
    }
}
