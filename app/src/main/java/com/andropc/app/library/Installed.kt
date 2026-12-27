package com.andropc.app.library

import android.content.Context
import java.io.File
import java.io.IOException
import java.nio.file.FileVisitResult
import java.nio.file.Files
import java.nio.file.Path
import java.nio.file.SimpleFileVisitor
import java.nio.file.attribute.BasicFileAttributes
import org.json.JSONArray
import org.json.JSONException
import org.json.JSONObject

/** A game that a setup program put into the Windows folder. [program] is inside [folder], with / between the names. */
data class Installed(val title: String, val folder: File, val program: String)

/** What is on Windows' drive C, to see afterwards what a setup program has added. */
class DriveState private constructor(
    private val drive: File,
    private val folders: Set<String>,
    /** Programs and shortcuts, with their size and time. */
    private val files: Map<String, Pair<Long, Long>>,
) {
    private class Link(val name: String, val program: String, val onDesktop: Boolean)

    /** The games that came or changed since [before], in any language and from any kind of setup program. */
    fun since(before: DriveState): List<Installed> {
        val changed = files.filter { (path, state) -> before.files[path] != state }.keys.sorted()
        val links = changed.filter { it.endsWith(LINK, ignoreCase = true) }.mapNotNull(::read)
        val programs = links.map { it.program } + changed.filter { it.endsWith(PROGRAM, ignoreCase = true) }
        return programs.mapNotNull { folderOf(it, before) }.distinct().mapNotNull { describe(it, links) }
    }

    private fun describe(folder: String, links: List<Link>): Installed? {
        val root = File(drive, folder)
        fun inside(link: Link) = link.program.removePrefix("$folder/")
        val here = links.filter { it.program.startsWith("$folder/") && !GameScanner.isHelper(inside(it)) }
            .sortedWith(compareBy({ !it.onDesktop }, { it.name.length }, { it.name }))
        val best = try {
            GameScanner.scan(PlainNode(root))?.executable
        } catch (_: IOException) {
            null
        } ?: return null
        val link = here.find { inside(it) == best } ?: here.firstOrNull()
        // The game itself says more about what it needs than the small program that Unreal games are started with.
        val program = if (link == null || GameScanner.isUnrealShipping(best)) best else inside(link)
        if (GameScanner.isHelper(program)) return null
        return Installed(link?.name ?: root.name, root, program)
    }

    /** The highest folder that is new, without those that only hold the next one, such as the maker's name. */
    private fun folderOf(program: String, before: DriveState): String? {
        val names = program.split('/').dropLast(1)
        if (names.isEmpty() || isElsewhere(program)) return null
        val paths = names.indices.map { names.take(it + 1).joinToString("/") }
        var at = paths.indexOfFirst { it !in before.folders }
        if (at < 0) return paths.last().takeUnless(::isShared)
        while (at < paths.lastIndex) {
            val only = File(drive, paths[at]).listFiles()?.singleOrNull() ?: break
            if (only.name != names[at + 1]) break
            at++
        }
        return paths[at].takeUnless(::isShared)
    }

    private fun read(path: String): Link? {
        val file = File(drive, path)
        val target = try {
            if (file.length() > LONGEST_LINK) null else Shortcut.target(file.readBytes())
        } catch (_: IOException) {
            null
        }
        val program = target?.let(::find)?.takeIf { it.endsWith(PROGRAM, ignoreCase = true) } ?: return null
        return Link(file.name.dropLast(LINK.length).trim(), program, "/desktop/" in path.lowercase())
    }

    /** The real names on the way to a Windows path, which may be written with other capitals. */
    private fun find(windowsPath: String): String? {
        if (!windowsPath.startsWith("C:\\", ignoreCase = true)) return null
        val found = mutableListOf<String>()
        var folder = drive
        for (name in windowsPath.drop(3).split('\\').filter { it.isNotEmpty() }) {
            val children = folder.list().orEmpty()
            val real = children.find { it == name } ?: children.find { it.equals(name, ignoreCase = true) }
                ?: children.filter { looksLike(name).matches(it) }.minOrNull() ?: return null
            found += real
            folder = File(folder, real)
        }
        return found.joinToString("/").takeIf { it.isNotEmpty() }
    }

    private fun looksLike(name: String) = Regex(
        name.split(Regex("${Shortcut.UNKNOWN}+")).joinToString(".+") { Regex.escape(it) }, RegexOption.IGNORE_CASE,
    )

    companion object {
        private const val PROGRAM = ".exe"
        private const val LINK = ".lnk"
        private const val LONGEST_LINK = 1_000_000

        /** What setup programs unpack for themselves, share between programs, or keep to remove the game again. */
        private val elsewhere = setOf("windows", "programdata", "temp", "common files", "installshield installation information", "package cache")

        private fun isElsewhere(path: String) = path.lowercase().split('/').dropLast(1).any { it in elsewhere }

        @Throws(IOException::class)
        fun of(drive: File): DriveState {
            val root = drive.toPath()
            val folders = mutableSetOf<String>()
            val files = mutableMapOf<String, Pair<Long, Long>>()
            fun name(path: Path) = root.relativize(path).joinToString("/")
            Files.walkFileTree(root, object : SimpleFileVisitor<Path>() {
                override fun preVisitDirectory(folder: Path, attributes: BasicFileAttributes): FileVisitResult {
                    if (folder == root) return FileVisitResult.CONTINUE
                    if (folder.parent == root && folder.fileName.toString().equals("windows", ignoreCase = true)) return FileVisitResult.SKIP_SUBTREE
                    folders += name(folder)
                    return FileVisitResult.CONTINUE
                }

                override fun visitFile(file: Path, attributes: BasicFileAttributes): FileVisitResult {
                    val end = file.fileName.toString().takeLast(LINK.length).lowercase()
                    if (end == PROGRAM || end == LINK) files[name(file)] = attributes.size() to attributes.lastModifiedTime().toMillis()
                    return FileVisitResult.CONTINUE
                }

                // Setup programs also delete files while the app looks.
                override fun visitFileFailed(file: Path, problem: IOException) = FileVisitResult.CONTINUE
            })
            return DriveState(drive, folders, files)
        }

        /** Whether a folder on the drive belongs to Windows or to several programs, so that it is not one game's own. */
        fun isShared(path: String): Boolean {
            val names = path.lowercase().split('/').filter { it.isNotEmpty() }
            return when (names.firstOrNull()) {
                null, "windows", "programdata" -> true
                "program files", "program files (x86)" -> names.size < 2
                // Such as users/player/AppData/Local.
                "users" -> names.size < 5
                else -> ".." in names
            }
        }
    }
}

fun installedStore(context: Context) = InstalledStore(File(context.filesDir, "installed.json"))

/** Hands the games that a setup program installed from the page that ran it to the library. */
class InstalledStore(private val file: File) {
    @Synchronized
    fun add(games: List<Installed>) {
        if (games.isEmpty()) return
        val all = (read() + games).distinctBy { it.folder }
        file.writeText(
            JSONArray(all.map { JSONObject().put("title", it.title).put("folder", it.folder.path).put("program", it.program) }).toString(),
        )
    }

    @Synchronized
    fun read(): List<Installed> = try {
        if (!file.exists()) {
            emptyList()
        } else {
            val array = JSONArray(file.readText())
            List(array.length()) { array.getJSONObject(it) }.map { Installed(it.getString("title"), File(it.getString("folder")), it.getString("program")) }
        }
    } catch (_: IOException) {
        emptyList()
    } catch (_: JSONException) {
        emptyList()
    }

    @Synchronized
    fun clear() {
        file.delete()
    }
}
