package com.andropc.app

import com.andropc.app.pe.CpuArch
import com.andropc.app.plan.LibraryCheck
import com.andropc.app.plan.Redistributable
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class LibraryCheckTest {
    @get:Rule
    val temp = TemporaryFolder()

    private fun folder(name: String, vararg files: Pair<String, ByteArray>) = temp.newFolder(name).also { root ->
        for ((path, bytes) in files) File(root, path).apply { parentFile!!.mkdirs() }.writeBytes(bytes)
    }

    @Test
    fun followsLibrariesOfTheGame() {
        val game = folder(
            "game",
            "Game.exe" to buildPe(listOf("KERNEL32.dll", "Engine.dll", "api-ms-win-crt-heap-l1-1-0.dll"), delayImports = listOf("nvapi64.dll")),
            "engine.DLL" to buildPe(listOf("kernel32.dll", "PhysXLoader.dll", "Game.exe", "sound.dll")),
            "sound.dll" to buildPe(listOf("OpenAL32.dll", "engine.dll")),
            "unused.dll" to buildPe(listOf("nothing.dll")),
            "sub/physxloader.dll" to buildPe(),
        )
        fun missing(vararg windows: String) = LibraryCheck.missing(File(game, "Game.exe")) { if (it == CpuArch.X86_64) windows.toSet() else emptySet() }
        assertEquals(setOf("openal32.dll", "physxloader.dll"), missing("kernel32.dll"))
        assertEquals(setOf("physxloader.dll"), missing("kernel32.dll", "openal32.dll"))
        assertEquals(emptySet<String>(), LibraryCheck.missing(File(game, "none.exe")) { emptySet() })
    }

    /** The year in the name of the whole folder says nothing. */
    @Test
    fun choosesInstallersFromTheGame() {
        val redist = "_CommonRedist"
        val none = ByteArray(1)
        val game = folder(
            "Racing 2010",
            "$redist/vcredist/2008/vcredist_x86.exe" to none, "$redist/vcredist/2010/vcredist_x86.exe" to none,
            "$redist/vcredist/2010/vcredist_x64.exe" to none, "$redist/vcredist/2015/vc_redist.x86.exe" to none,
            "$redist/PhysX/PhysX-9.14.0702-SystemSoftware.msi" to none, "$redist/OpenAL/2.0.7.0/oalinst.exe" to none,
            "$redist/DirectX/Jun2010/DXSETUP.exe" to none, "Game.exe" to none,
        )
        fun found(arch: CpuArch, vararg missing: String) =
            Redistributable.find(game, missing.toSet(), arch).map { it.second.relativeTo(game).invariantSeparatorsPath.removePrefix("$redist/") }
        assertEquals(listOf("vcredist/2010/vcredist_x86.exe"), found(CpuArch.X86, "mfc100u.dll"))
        assertEquals(listOf("vcredist/2010/vcredist_x64.exe"), found(CpuArch.X86_64, "mfc100.dll"))
        assertEquals(listOf("vcredist/2008/vcredist_x86.exe", "vcredist/2015/vc_redist.x86.exe"), found(CpuArch.X86, "mfc90.dll", "atl140.dll"))
        assertEquals(listOf("OpenAL/2.0.7.0/oalinst.exe", "PhysX/PhysX-9.14.0702-SystemSoftware.msi"), found(CpuArch.X86, "openal32.dll", "physxloader.dll"))
        assertEquals(listOf("DirectX/Jun2010/DXSETUP.exe"), found(CpuArch.X86, "xactengine2_10.dll"))
        assertEquals(emptyList<String>(), found(CpuArch.X86, "mfc42.dll", "steam_api.dll", "own.dll"))

        val plain = folder("Racing", "redist/vcredist_x86.exe" to none, "redist/vcredist_x64.exe" to none)
        assertEquals(listOf("vcredist_x86.exe"), Redistributable.find(plain, setOf("mfc80.dll"), CpuArch.X86).map { it.second.name })
    }
}
