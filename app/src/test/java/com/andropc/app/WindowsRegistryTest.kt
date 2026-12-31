package com.andropc.app

import com.andropc.app.engine.Cores
import com.andropc.app.engine.WindowsRegistry
import org.junit.Assert.assertEquals
import org.junit.Test

class WindowsRegistryTest {
    private val usual = """
        WINE REGISTRY Version 2
        ;; All keys relative to \\User\\S-1-5-21-0-0-0-1000

        [Software\\Wine\\Drivers] 1766000000
        #time=1dc6f00
        "Graphics"="null"

        [Software\\Wine] 1766000001
        #time=1dc6f01
        "Other"="Version"

        [Volatile Environment] 1766000002
        "Version"="mine"

    """.trimIndent()

    @Test
    fun setsAndTakesBackTheVersion() {
        val seven = WindowsRegistry.withVersion(usual, "win7")!!
        assertEquals(usual.replace("#time=1dc6f01\n", "#time=1dc6f01\n\"Version\"=\"win7\"\n"), seven)
        assertEquals(null, WindowsRegistry.withVersion(seven, "win7"))
        assertEquals(seven.replace("win7", "win11"), WindowsRegistry.withVersion(seven, "win11"))
        assertEquals(usual, WindowsRegistry.withVersion(seven, null))
        assertEquals(null, WindowsRegistry.withVersion(usual, null))
    }

    /** As the app writes it before the first start: without this key and without times. */
    @Test
    fun addsTheKeyWhereThereIsNone() {
        val new = "WINE REGISTRY Version 2\n\n[Software\\\\Wine\\\\Drivers]\n\"Graphics\"=\"null\"\n"
        val text = WindowsRegistry.withVersion(new, "winxp64")!!
        assertEquals("$new\n[Software\\\\Wine]\n\"Version\"=\"winxp64\"\n", text)
        assertEquals("win10", WindowsRegistry.withVersion(text, "win10")!!.substringAfter("\"Version\"=\"").substringBefore('"'))
        assertEquals(null, WindowsRegistry.withVersion(new, null))
    }

    /** The phone of the tests: two slow cores, three and two faster ones, and the fastest. */
    @Test
    fun takesTheFastestCores() {
        val phone = listOf(2265600, 2265600, 3148800, 3148800, 3148800, 2956800, 2956800, 3398400)
        assertEquals(listOf("80", "90", "98", "9c", "dc", "fc", "fe"), (1..7).map { Cores.mask(it, phone) })
        assertEquals(listOf(null, null, null), listOf(0, 8, 12).map { Cores.mask(it, phone) })
        assertEquals("a phone that does not tell", "c0", Cores.mask(2, List(8) { 0 }))
    }
}
