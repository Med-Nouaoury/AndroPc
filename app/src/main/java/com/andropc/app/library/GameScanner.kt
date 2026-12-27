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

enum class GameEngine { UNITY, UNREAL }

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
                } else if (child.name.endsWith(".exe", ignoreCase = true)) {
                    entries += Entry(prefix + child.name, child, children)
                }
            }
        }

        val ranked = entries.sortedWith(ranking(root.name))
        val ordered = ranked.filter { it.path == preferred } + ranked.filter { it.path != preferred }
        for (entry in ordered) {
            val info = analyze(entry.node) ?: continue
            return describe(entry, info, ranked.map { it.path }, folders)
        }
        return null
    }

    private fun describe(entry: Entry, info: PeInfo, all: List<String>, folders: Set<String>): GameScan {
        val siblingNames = entry.siblings.map { it.name.lowercase() }
        val engine = when {
            "unityplayer.dll" in siblingNames ||
                entry.node.name.dropLast(4).lowercase() + "_data" in siblingNames -> GameEngine.UNITY
            isUnrealShipping(entry.node.name) -> GameEngine.UNREAL
            else -> null
        }
        var apis = apisOf(info.imports)
        if (apis.isEmpty()) {
            apis = entry.siblings
                .filter { it.name.endsWith(".dll", ignoreCase = true) && !isSystemLayer(it.name) }
                .take(100)
                .flatMapTo(sortedSetOf()) { dll -> analyze(dll)?.let { apisOf(it.imports) }.orEmpty() }
        }
        val guessed = apis.isEmpty() && engine != null
        if (guessed) apis = setOf(GraphicsApi.D3D11)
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

    private fun isUnrealShipping(name: String) = name.contains("-shipping", ignoreCase = true)

    private val helperWords = listOf(
        "unins", "setup", "install", "redist", "crash", "report", "dxwebsetup", "dotnet",
        "easyanticheat", "battleye", "beservice", "updater", "patcher", "cefprocess", "helper",
    )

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
