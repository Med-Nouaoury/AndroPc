package com.andropc.app

import com.andropc.app.engine.DriverChoice
import com.andropc.app.engine.ProgramRun
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DriverChoiceTest {
    private fun output(ratios: String, wrong: String = "") = """
        Playcrest: device 1 old pages 0 wide 0
        pace, millionths of a second: pictures 900.00 990.00 steps 14.10 15.40 near 1.60 1.70
        pace, processor: pictures 1.97 0.78 steps 0.25 0.24 near 0.31 0.31
        pace, new to old: $ratios
        $wrong
        pace, same result=${if (wrong.isEmpty()) "ok" else "failed"}
    """.trimIndent()

    @Test
    fun usesOnlyWhatIsFasterBothTimes() {
        assertEquals("", DriverChoice.compare(output("atlas 0.950 0.940 near 0.700 0.720 scattered 0.600 0.610"), "p"))
        assertEquals("p", DriverChoice.compare(output("atlas 1.050 1.040 near 1.100 1.020 scattered 1.000 1.010"), "p"))
        // As fast as before is no reason to do something in another way, and one of a few percent is only luck.
        assertEquals("p", DriverChoice.compare(output("atlas 0.995 0.990 near 1.000 0.992 scattered 0.995 0.999"), "p"))
        // The second time shows that not the way made it fast, but which of the two devices came first.
        assertEquals("p", DriverChoice.compare(output("pictures 0.900 1.080 near 0.920 1.050"), "p"))
        // Only what a way can change counts for it.
        assertEquals("", DriverChoice.compare(output("steps 0.960 0.960 whole 0.800 0.790 rooms 0.890 0.900 atlas 1.300 1.300"), "w"))
        // Two ways in one test: each is judged by its own parts.
        assertEquals("w", DriverChoice.compare(output("steps 1.010 1.000 rooms 1.020 1.010 hidden 0.500 0.520 plain 0.500 0.500"), "wh"))
        assertEquals("h", DriverChoice.compare(output("steps 0.900 0.910 rooms 0.890 0.900 hidden 1.000 0.999"), "wh"))
        assertEquals("wh", DriverChoice.compare(output("steps 0.900 0.910 hidden 0.500 0.500", "hidden: 9 of 5116800 bytes differ, 5000000 filled"), "wh"))
        // Large pages were answered for good, later memory and smaller textures have tests of their own, all others are asked on every phone.
        assertEquals(DriverChoice.WAYS.toSet() - 'p' - DriverChoice.LATER - DriverChoice.FEWER, DriverChoice.QUESTIONS.joinToString("").toSet())
    }

    /** What 0.9.1 measured on a Galaxy S24 Ultra. The first device was faster at reading 256 MB, whichever way it had. */
    @Test
    fun decidesRightForTheTestPhone() {
        val pages = "pictures 1.162 1.161 shadows 1.000 1.000 atlas 1.108 1.086 textures 1.050 1.059 rooms 0.988 0.983 steps 1.006 1.014 whole 1.000 0.999 near 0.773 1.575 scattered 0.850 1.492"
        assertEquals("p", DriverChoice.compare(output(pages), "p"))
        val joined = "pictures 0.978 1.012 shadows 1.001 1.000 atlas 1.040 0.994 textures 0.997 0.973 rooms 0.860 0.865 steps 0.960 0.966 whole 0.787 0.788 near 0.802 1.313 scattered 0.636 1.328"
        assertEquals("", DriverChoice.compare(output(joined), "w"))
    }

    @Test
    fun neverUsesAWrongWay() {
        val fast = "steps 0.500 0.500 rooms 0.500 0.500 near 0.500 0.500"
        assertEquals("w", DriverChoice.compare(output(fast, "rooms: 1 of 8388608 bytes differ, 8000000 filled"), "w"))
        assertEquals("p", DriverChoice.compare(output(fast, "near: 4 of 5242880 bytes differ, 5000000 filled"), "p"))
        // The test did not get to its end, or says only half.
        assertEquals("p", DriverChoice.compare("screen=1920x1080\ndirectx11=failed 80004005\n", "p"))
        assertEquals("p", DriverChoice.compare("", "p"))
        assertEquals("p", DriverChoice.compare(output("steps 0.500 near 0.500"), "p"))
    }

    /** A driver that is not used says in every report why. */
    @Test
    fun tellsWhatFailed() {
        assertEquals("rows of 64: stopped after 40 s", DriverChoice.failure("rows of 64", ProgramRun(null, 40_010, "window=ok\n")))
        assertEquals("DirectX 11: exit code 1, device=failed 887a0005", DriverChoice.failure("DirectX 11", ProgramRun(1, 900, "window=ok\ndevice=failed 887a0005\nresult=failed\n")))
        val older = DriverChoice("older", "1", measured = "rows of 64: exit code 1; rows of 256: exit code 1")
        assertEquals(older, DriverChoice.read(older.write()))
        assertTrue(DriverChoice("64", old = "p").hasNewWays)
        assertTrue(DriverChoice("64").hasNewWays)
        assertTrue(DriverChoice("64", old = "hwp").hasNewWays)
        assertFalse(DriverChoice("64", old = "hwplf").hasNewWays)
    }

    @Test
    fun survivesBeingWritten() {
        val choice = DriverChoice("64", "0.98", "p", DriverChoice.summary(output("steps 1.000 1.010", "steps: 4 of 2621440 bytes differ, 2000000 filled")))
        assertEquals(choice, DriverChoice.read(choice.write()))
        assertEquals(
            "own, rows of 64 bytes, reading them takes 0.98, old ways: p, pictures 900.0/990.0 steps 14.1/15.4/1.0/1.01 near 1.6/1.7, different: steps", choice.describe(),
        )
        assertEquals(DriverChoice("256"), DriverChoice.read(DriverChoice("256").write()))
        assertEquals("older", DriverChoice.read("older").rows)
        assertEquals("no times, no answer", DriverChoice.summary("nothing"))
        assertEquals("no times, directx11=failed 80004005", DriverChoice.summary("window=ok\ndirectx11=failed 80004005\n"))
    }

    @Test
    fun tellsWhatLaterMemorySaves() {
        val output = "files: 10485760 and 10485760 of 10485760 bytes\n256 MB to write: takes 0 MB empty, 171 MB two thirds used, 256 MB full\na list of a million: takes 0 MB empty, 5 MB with a few entries\nthe first touch: takes 41 us, the slowest 130 us\n"
        assertEquals("later: 0/171/256 list 0/5 touch 41/130 us", DriverChoice.saved(output))
        assertEquals("later: ? list ? touch ?", DriverChoice.saved("device=failed 80004005\n"))
    }

    @Test
    fun tellsWhatSmallerTexturesSave() {
        assertEquals("fewer: 32.0/88.0", DriverChoice.fewer("textures: 34.5 MB by what DirectX says, 26.7 MB taken\na crowd: 88.0 MB by what DirectX says, 32.0 MB taken\nfewer=ok\n"))
        assertEquals("fewer: ?", DriverChoice.fewer("device=failed 80004005\n"))
    }

    /** The next try then leaves this part out. */
    @Test
    fun knowsWhereADriverStopped() {
        assertEquals("rooms", DriverChoice.lastPart("screen=1950x900\nalone, first pictures\nalone, first rooms\n"))
        assertEquals("hidden", DriverChoice.lastPart("alone, first told\nalone, now pictures\nalone, pictures: 1152.05@680 1150.10@629-680 average 82.545\nalone, now hidden\n"))
        assertEquals(null, DriverChoice.lastPart("directx11=failed 80004005\nresult=failed"))
    }
}
