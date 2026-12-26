package com.andropc.app

import com.andropc.app.library.AntiCheat
import com.andropc.app.library.FileNode
import com.andropc.app.library.Game
import com.andropc.app.library.GameEngine
import com.andropc.app.library.GameLibrary
import com.andropc.app.library.GameScanner
import com.andropc.app.library.GraphicsApi
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.nio.channels.SeekableByteChannel
import java.nio.file.Files

class GameScannerTest {
    @get:Rule
    val temp = TemporaryFolder()

    private class DiskNode(private val file: File) : FileNode {
        override val name: String get() = file.name
        override val isDirectory get() = file.isDirectory
        override val size get() = file.length()
        override fun children() = file.listFiles().orEmpty().map(::DiskNode)
        override fun <T> read(block: (SeekableByteChannel) -> T): T =
            Files.newByteChannel(file.toPath()).use(block)
    }

    private fun game(name: String, vararg files: Pair<String, ByteArray>): DiskNode {
        val root = temp.newFolder(name)
        for ((path, bytes) in files) {
            File(root, path).apply { parentFile!!.mkdirs() }.writeBytes(bytes)
        }
        return DiskNode(root)
    }

    @Test
    fun picksTheGameAndNotItsHelpers() {
        val scan = GameScanner.scan(
            game(
                "My Game",
                "unins000.exe" to buildPe() + ByteArray(50_000),
                "_CommonRedist/vcredist_x64.exe" to buildPe() + ByteArray(90_000),
                "Launcher.exe" to buildPe() + ByteArray(40_000),
                "bin/play.exe" to buildPe(listOf("d3d9.dll"), machine = 0x014C),
            ),
        )!!
        assertEquals("bin/play.exe", scan.executable)
        assertEquals(setOf(GraphicsApi.D3D9), scan.apis)
        assertEquals(4, scan.executables.size)
    }

    @Test
    fun prefersUnrealShippingProgram() {
        val scan = GameScanner.scan(
            game(
                "Shooter",
                "Shooter.exe" to buildPe(),
                "Shooter/Binaries/Win64/Shooter-Win64-Shipping.exe" to
                    buildPe(listOf("d3d11.dll"), listOf("d3d12.dll")),
                "Shooter/Binaries/Win64/EasyAntiCheat/x.txt" to ByteArray(1),
            ),
        )!!
        assertEquals(GameEngine.UNREAL, scan.engine)
        assertEquals(setOf(GraphicsApi.D3D11, GraphicsApi.D3D12), scan.apis)
        assertEquals(setOf(AntiCheat.EASY_ANTI_CHEAT), scan.antiCheat)
    }

    @Test
    fun readsApiFromUnityPlayerAndGuessesWhenItIsSilent() {
        val read = GameScanner.scan(
            game("A", "A.exe" to buildPe(), "UnityPlayer.dll" to buildPe(listOf("opengl32.dll"))),
        )!!
        assertEquals(setOf(GraphicsApi.OPENGL), read.apis)
        assertFalse(read.apisGuessed)

        val guessed = GameScanner.scan(game("B", "B.exe" to buildPe(), "UnityPlayer.dll" to buildPe()))!!
        assertEquals(setOf(GraphicsApi.D3D11), guessed.apis)
        assertTrue(guessed.apisGuessed)
    }

    @Test
    fun usersChoiceWinsAndBrokenProgramsAreSkipped() {
        val root = game(
            "G",
            "G.exe" to ByteArray(500),
            "a.exe" to buildPe(listOf("d3d9.dll")),
            "b.exe" to buildPe(listOf("d3d11.dll")),
        )
        assertEquals("a.exe", GameScanner.scan(root)!!.executable)
        assertEquals("b.exe", GameScanner.scan(root, preferred = "b.exe")!!.executable)
        assertNull(GameScanner.scan(game("Empty", "readme.txt" to ByteArray(3))))
    }

    @Test
    fun libraryKeepsGamesAndReportsDamage() {
        val file = File(temp.root, "games.json")
        val library = GameLibrary(file)
        assertEquals(emptyList<Game>(), library.load())
        val scan = GameScanner.scan(
            game("قصة", "g.exe" to buildPe(listOf("d3d11.dll")), "BattlEye/a" to ByteArray(1)),
        )!!
        val games = listOf(Game("1", "قصة", "content://x", scan), Game("2", "B", "content://y", scan))
        library.save(games)
        library.save(games)
        assertEquals(games, library.load())
        file.writeText("{\"games\": [")
        assertThrows(IOException::class.java) { library.load() }
    }
}
