package com.andropc.app

import com.andropc.app.library.DriveState
import com.andropc.app.library.Installed
import com.andropc.app.library.InstalledStore
import com.andropc.app.library.Shortcut
import com.andropc.app.library.deleteTree
import com.andropc.app.library.storagePath
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.Charset
import java.nio.file.Files

class InstalledTest {
    @get:Rule
    val temp = TemporaryFolder()

    private lateinit var drive: File
    private lateinit var before: DriveState

    private val desktop = "users/Public/Desktop"
    private val startMenu = "ProgramData/Microsoft/Windows/Start Menu/Programs"

    /** As Wine makes it. */
    @Before
    fun makeDrive() {
        drive = temp.newFolder("drive_c")
        listOf("windows/system32", "Program Files (x86)/Common Files", "Program Files", desktop, startMenu, "users/player/AppData/Local/Temp").forEach {
            File(drive, it).mkdirs()
        }
        before = DriveState.of(drive)
    }

    private fun put(path: String, bytes: ByteArray = buildPe()) = File(drive, path).apply { parentFile!!.mkdirs() }.writeBytes(bytes)

    private fun since() = DriveState.of(drive).since(before)

    private fun found(title: String, folder: String, program: String) = Installed(title, File(drive, folder), program)

    @Test
    fun findsAGameByItsShortcut() {
        put("Program Files (x86)/Maker/Big Game/bin/bg.exe")
        put("Program Files (x86)/Maker/Big Game/bin/editor.exe", buildPe() + ByteArray(9000))
        put("Program Files (x86)/Maker/Big Game/unins000.exe")
        put("$desktop/Big Game II.lnk", shortcut("C:\\PROGRAM FILES (X86)\\Maker\\Big Game\\bin\\BG.exe"))
        put("$startMenu/Maker/Uninstall Big Game II.lnk", shortcut("C:\\Program Files (x86)\\Maker\\Big Game\\unins000.exe"))
        put("$startMenu/Maker/Website.lnk", shortcut("C:\\nothing.exe"))
        // What a setup program unpacks for itself, and what comes with Windows.
        put("users/player/AppData/Local/Temp/is-1/setup.exe")
        put("Program Files (x86)/Common Files/Maker/tool.exe")
        put("windows/new.exe")
        assertEquals(listOf(found("Big Game II", "Program Files (x86)/Maker/Big Game", "bin/bg.exe")), since())
    }

    @Test
    fun findsGamesWithoutShortcuts() {
        put("GOG Games/Old Game/old.exe")
        put("GOG Games/Old Game/data/a.bin", ByteArray(5))
        assertEquals(listOf(found("Old Game", "GOG Games/Old Game", "old.exe")), since())
        // The next one goes beside it, and the first stays out.
        before = DriveState.of(drive)
        put("GOG Games/Second/second.exe")
        assertEquals(listOf(found("Second", "GOG Games/Second", "second.exe")), since())
        before = DriveState.of(drive)
        assertEquals(emptyList<Installed>(), since())
    }

    @Test
    fun startsUnrealGamesDirectly() {
        put("Games/Shooter/Shooter.exe")
        put("Games/Shooter/Shooter/Binaries/Win64/Shooter-Win64-Shipping.exe")
        put("$desktop/The Shooter.lnk", shortcut("C:\\Games\\Shooter\\Shooter.exe"))
        assertEquals(listOf(found("The Shooter", "Games/Shooter", "Shooter/Binaries/Win64/Shooter-Win64-Shipping.exe")), since())
    }

    /** Shortcuts have these letters in a code page that they do not name. */
    @Test
    fun understandsNamesInOtherAlphabets() {
        put("Program Files/لعبة كبيرة/لعبة.exe")
        put("$desktop/لعبة.lnk", shortcut("C:\\Program Files\\لعبة كبيرة\\لعبة.exe", charset("windows-1256")))
        assertEquals(listOf(found("لعبة", "Program Files/لعبة كبيرة", "لعبة.exe")), since())
    }

    @Test
    fun seesAnUpdateOfAGame() {
        put("Games/G/g.exe")
        before = DriveState.of(drive)
        put("Games/G/g.exe", buildPe() + ByteArray(10))
        assertEquals(listOf(found("G", "Games/G", "g.exe")), since())
    }

    @Test
    fun leavesOutWhatIsNoGame() {
        put("Program Files/Tools/vcredist_x86.exe")
        put("lonely.exe")
        put("Program Files/Broken/broken.exe", ByteArray(300))
        put("$desktop/bad.lnk", ByteArray(90))
        assertEquals(emptyList<Installed>(), since())
    }

    @Test
    fun readsShortcuts() {
        val path = "C:\\Games\\A\\a.exe"
        assertEquals(path, Shortcut.target(shortcut(path)))
        assertEquals(path, Shortcut.target(shortcut(path, idList = 38)))
        assertEquals("C:\\لعبة\\a.exe", Shortcut.target(shortcut("C:\\لعبة\\a.exe", wide = true)))
        assertEquals("C:\\${Shortcut.UNKNOWN}\\a.exe", Shortcut.target(shortcut("C:\\é\\a.exe", charset("windows-1252"))))
        assertNull(Shortcut.target(ByteArray(0)))
        assertNull(Shortcut.target(shortcut(path).copyOf(100)))
        assertNull(Shortcut.target(shortcut(path).also { it[0x14] = 0 }))
    }

    @Test
    fun knowsWhatMustNotBeDeleted() {
        listOf("", "windows", "Windows/system32", "Program Files", "Program Files (x86)", "ProgramData/x", "users/player/AppData/Local", "Games/../windows")
            .forEach { assertTrue(it, DriveState.isShared(it)) }
        listOf("Games", "Program Files/G", "users/player/AppData/Local/G").forEach { assertFalse(it, DriveState.isShared(it)) }
    }

    /** The Windows folder has links to the player's own files. */
    @Test
    fun deletesLinksAndNotWhatTheyLeadTo() {
        val own = temp.newFolder("own").also { File(it, "photo").writeText("mine") }
        try {
            Files.createSymbolicLink(File(drive, "z").toPath(), own.toPath())
        } catch (_: IOException) {
            // Windows allows links only to some users.
            assumeTrue(false)
        }
        deleteTree(drive)
        assertFalse(drive.exists())
        assertEquals("mine", File(own, "photo").readText())
        deleteTree(drive)
    }

    @Test
    fun handsGamesToTheLibrary() {
        val store = InstalledStore(File(temp.root, "installed.json"))
        assertEquals(emptyList<Installed>(), store.read())
        val game = found("لعبة", "Games/G", "g.exe")
        store.add(listOf(game))
        store.add(listOf(found("B", "Games/B", "b.exe"), game))
        assertEquals(listOf(game, found("B", "Games/B", "b.exe")), store.read())
        store.clear()
        assertEquals(emptyList<Installed>(), store.read())
    }

    @Test
    fun knowsAndroidsInnerNamesOfFiles() {
        val path = "/storage/emulated/0/Download/My Game/setup.exe"
        listOf("/storage/emulated/0", "/data/media/0", "/mnt/user/0/emulated/0", "/mnt/pass_through/0/emulated/0").forEach {
            assertEquals(path, storagePath("$it/Download/My Game/setup.exe"))
        }
        listOf("/storage", "/mnt/media_rw", "/mnt/user/0").forEach { assertEquals("/storage/1A2B-3C4D/setup.exe", storagePath("$it/1A2B-3C4D/setup.exe")) }
        assertNull(storagePath("/data/user/0/com.other.app/files/setup.exe"))
        assertNull(storagePath("pipe:[123]"))
    }
}

/** Like those that Wine writes. With [wide] the path is also there in UTF-16, as Windows does for other letters. */
private fun shortcut(path: String, charset: Charset = Charsets.US_ASCII, idList: Int = 0, wide: Boolean = false): ByteArray {
    val plain = path.toByteArray(charset) + 0
    val unicode = if (wide) (path + "\u0000").toByteArray(Charsets.UTF_16LE) else ByteArray(0)
    val header = if (wide) 0x24 else 0x1C
    val out = ByteBuffer.allocate(0x4C + (if (idList > 0) 2 + idList else 0) + header + plain.size + 1 + unicode.size + 2).order(ByteOrder.LITTLE_ENDIAN)
    out.putInt(0, 0x4C).putInt(0x14, 0x82 or if (idList > 0) 1 else 0)
    out.position(0x4C)
    if (idList > 0) out.putShort(idList.toShort()).put(ByteArray(idList) { 7 })
    val info = out.position()
    val end = header + plain.size
    out.putInt(end + 1 + unicode.size + 2).putInt(header).putInt(1).putInt(0).putInt(header).putInt(0).putInt(end)
    // The second half of the path is empty, once in each kind of letters.
    if (wide) out.putInt(end + 1).putInt(end + 1 + unicode.size)
    out.position(info + header)
    out.put(plain).put(0).put(unicode)
    return out.array()
}
