package com.andropc.app.plan

import com.andropc.app.pe.CpuArch
import com.andropc.app.pe.PeAnalyzer
import com.andropc.app.pe.PeInfo
import java.io.File
import java.io.IOException
import java.nio.file.Files

/** Finds out before a start which libraries a program would look for in vain. */
object LibraryCheck {
    private const val MOST_FILES = 400

    /** Names that Windows itself turns into those of real libraries. */
    private fun isVirtual(name: String) = name.startsWith("api-ms-") || name.startsWith("ext-ms-")

    /**
     * The libraries that [program], or one that it brings along, cannot start without, and that are neither beside it nor in
     * [windows], which gets lower-case names for each kind of processor.
     */
    fun missing(program: File, windows: (CpuArch) -> Set<String>): Set<String> {
        val own = program.parentFile?.listFiles().orEmpty().filter { it.isFile }.associateBy { it.name.lowercase() }
        val start = read(program) ?: return emptySet()
        val system = windows(start.arch)
        val missing = sortedSetOf<String>()
        val seen = mutableSetOf<String>()
        val queue = ArrayDeque(listOf(start))
        while (queue.isNotEmpty() && seen.size < MOST_FILES) {
            for (name in queue.removeFirst().let { it.imports - it.delayed }) {
                if (isVirtual(name) || !seen.add(name)) continue
                val file = own[name]
                if (file != null) read(file)?.let(queue::add) else if (name !in system) missing += name
            }
        }
        return missing
    }

    fun read(file: File): PeInfo? = try {
        Files.newByteChannel(file.toPath()).use(PeAnalyzer::analyze)
    } catch (_: IOException) {
        null
    }
}

/** Installers for parts of Windows that many games bring along. On a PC the store or the game's own installer runs them. */
enum class Redistributable(private val libraries: Regex, private val installers: Regex, vararg val quiet: String) {
    VISUAL_CPP(Regex("""(?:msvc[rp]|vcomp|vcruntime|concrt|atl|mfcm?)(\d{2,3})(?:u|_.*)?\.dll"""), Regex("""vc_?redist.*\.exe"""), "/q") {
        override fun suits(installer: String, missing: Set<String>, arch: CpuArch, all: List<String>): Boolean {
            val name = installer.substringAfterLast('/').lowercase()
            val isFor64 = "x64" in name || "amd64" in name
            if ("arm" in name || isFor64 != (arch == CpuArch.X86_64)) return false
            val years = missing.mapNotNull { libraries(it)?.groupValues?.get(1) }.flatMap { YEARS[it].orEmpty() }
            fun hasYear(path: String, from: Iterable<String>) = from.any { it in path }
            // Without a year in any path there is no way to choose, and too many do no harm.
            return years.isNotEmpty() && (hasYear(installer, years) || all.none { hasYear(it, YEARS.values.flatten()) })
        }
    },
    PHYSX(Regex("""(?:physx|nxc).*\.dll"""), Regex("""physx.*\.(?:exe|msi)"""), "/quiet"),
    OPENAL(Regex("""(?:openal32|wrap_oal)\.dll"""), Regex("""oalinst.*\.exe"""), "/s"),
    DIRECTX(Regex("""(?:d3dx|d3dcompiler_|d3dcsx|xinput|xaudio|x3daudio|xactengine|xapofx).*\.dll"""), Regex("""dxsetup\.exe"""), "/silent");

    protected fun libraries(name: String) = libraries.matchEntire(name)

    /** Paths are inside the game's folder, with / between the names. */
    protected open fun suits(installer: String, missing: Set<String>, arch: CpuArch, all: List<String>) = true

    companion object {
        private val YEARS = mapOf(
            "80" to listOf("2005"), "90" to listOf("2008"), "100" to listOf("2010"), "110" to listOf("2012"), "120" to listOf("2013"),
            "140" to listOf("2015", "2017", "2019", "2022"),
        )
        private const val DEEPEST = 7
        private const val MOST_FILES = 40_000

        /** The installers in the game's folder that may bring what is [missing]. */
        fun find(folder: File, missing: Set<String>, arch: CpuArch): List<Pair<Redistributable, File>> {
            val wanted = entries.filter { kind -> missing.any { kind.libraries(it) != null } }
            if (wanted.isEmpty()) return emptyList()
            val files = folder.walkTopDown().maxDepth(DEEPEST).take(MOST_FILES).filter { it.isFile }
                .mapNotNull { file -> wanted.firstOrNull { it.installers.matches(file.name.lowercase()) }?.let { it to file } }
                .sortedBy { it.second.path }.toList()
            fun inside(file: File) = file.relativeTo(folder).invariantSeparatorsPath
            return files.filter { (kind, file) -> kind.suits(inside(file), missing, arch, files.filter { it.first == kind }.map { inside(it.second) }) }
        }
    }
}
