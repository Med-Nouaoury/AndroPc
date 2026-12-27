package com.andropc.app

import com.andropc.app.engine.EngineTest
import com.andropc.app.engine.ProgramRun
import com.andropc.app.engine.TarReader
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import org.tukaani.xz.XZInputStream
import java.io.File
import java.io.IOException

class EngineTestTest {
    @get:Rule
    val temp = TemporaryFolder()

    @Test
    fun passesOnlyWhenTheProgramSaysSo() {
        val good = "arch=x86_64\nresult=ok\n"
        assertEquals(EngineTest.Passed(12, good), ProgramRun(0, 12, good).judge())
        assertTrue(ProgramRun(0, 12, "arch=x86_64\n").judge() is EngineTest.Failed)
        assertTrue(ProgramRun(1, 12, "result=failed\n").judge() is EngineTest.Failed)
        assertTrue(ProgramRun(139, 12, good).judge() is EngineTest.Failed)
        assertTrue((ProgramRun(null, 12, "").judge() as EngineTest.Failed).log.contains("stopped"))
    }

    @Test
    fun refusesTarNamesOutsideTheFolder() {
        val header = ByteArray(1536)
        "../evil".toByteArray().copyInto(header)
        "00000000000".toByteArray().copyInto(header, 124)
        header[156] = '0'.code.toByte()
        assertThrows(IOException::class.java) { TarReader.unpack(header.inputStream(), temp.newFolder("in")) }
        assertTrue(!File(temp.root, "evil").exists())
    }

    /** Unpacks the smallest real part and checks the list of files over all of them stays complete. */
    @Test
    fun unpacksWhatTheEngineScriptPacked() {
        val assets = File("src/main/assets/wine")
        assumeTrue("engine/wine.py has not run", File(assets, "version").exists())
        val parts = assets.listFiles { f -> f.name.startsWith("part") }!!
        val (_, _, count) = File(assets, "version").readText().split(' ')
        assertEquals(count.toInt(), parts.size)
        val last = File(assets, "part${parts.size - 1}.tar.xz")
        var files = 0
        last.inputStream().buffered().use { TarReader.unpack(XZInputStream(it), temp.root) { files++ } }
        assertEquals(files, temp.root.walk().count { it.isFile })
        assertTrue(File(temp.root, "share/wine/nls/l_intl.nls").length() > 0)
        assertTrue(File(temp.root, "share/wine/wine.inf").length() > 0)
    }

    /** Windows takes a library for its own only with this mark, and then looks for the Android half of it. */
    @Test
    fun unpacksTheVideoParts() {
        val assets = File("src/main/assets/wine")
        assumeTrue("engine/video.py has not run", File(assets, "added.txt").exists())
        File(assets, "added.tar.xz").inputStream().buffered().use { TarReader.unpack(XZInputStream(it), temp.root) }
        assertTrue(File(temp.root, "lib/wine/aarch64-unix/winegstreamer.so").length() > 0)
        for ((cpu, layer) in listOf("x86_64-windows" to "x64", "i386-windows" to "x86")) {
            val library = File(temp.root, "lib/wine/$cpu/winegstreamer.dll").readBytes()
            assertEquals("Wine builtin DLL", String(library, 64, 16))
            assertTrue(library.contentEquals(File("src/main/assets/layers/$layer/winegstreamer.dll").readBytes()))
        }
    }

    /** crypt32 and secur32 open the first one by name; it needs the others beside it. */
    @Test
    fun unpacksTheSecureConnection() {
        val assets = File("src/main/assets/wine")
        assumeTrue("engine/secure.py has not run", File(assets, "added.txt").exists())
        File(assets, "added.tar.xz").inputStream().buffered().use { TarReader.unpack(XZInputStream(it), temp.root) }
        for (name in listOf("libgnutls.so", "libgmp.so", "libnettle.so.8", "libhogweed.so.6", "libtasn1.so", "libunistring.so")) {
            assertTrue(name, File(temp.root, "lib/$name").length() > 0)
        }
    }

    /** The archive has no links, because their targets are too long for it. The app makes them from a list. */
    @Test
    fun unpacksDotnetWithItsLinks() {
        val assets = File("src/main/assets/wine")
        assumeTrue("engine/dotnet.py has not run", File(assets, "dotnet.txt").exists())
        File(assets, "dotnet.tar.xz").inputStream().buffered().use { TarReader.unpack(XZInputStream(it), temp.root) }
        val mono = File(temp.root, "share/mono")
        for (cpu in listOf("x86", "x86_64")) assertTrue(cpu, File(mono, "bin/libmono-2.0-$cpu.dll").length() > 0)
        assertTrue(File(mono, "support/winemono-support.msi").length() > 0)
        val links = File(mono, "links").readLines().map { it.split('\t') }
        assertTrue(links.isNotEmpty())
        for ((name, target) in links) {
            assertTrue(target, File(mono, target).exists())
            assertTrue(name, !File(mono, name).exists())
        }
    }
}
