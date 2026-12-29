package com.andropc.app

import com.andropc.app.engine.DriverChoice
import org.junit.Assert.assertEquals
import org.junit.Test

class DriverChoiceTest {
    private fun output(ratios: String, wrong: String = "") = """
        Playcrest: device 1 old memory 0 steps 0 draws 0
        pace, millionths of a second: pictures 900.00 990.00 steps 14.10 15.40 draws 1.60 1.70
        pace, processor: pictures 1.97 0.78 steps 0.25 0.24 draws 0.31 0.31
        pace, new to old: $ratios
        pace, side by side: 0.91 0.93
        $wrong
        pace, same result=${if (wrong.isEmpty()) "ok" else "failed"}
    """.trimIndent()

    @Test
    fun keepsTheFasterWay() {
        val good = "pictures 0.910 shadows 0.900 textures 1.000 rooms 0.950 steps 0.916 whole 1.000 draws 0.941 together 1.000 all 0.950"
        assertEquals("", DriverChoice.compare(output(good), "m"))
        assertEquals("", DriverChoice.compare(output(good), "sd"))
        val slower = "pictures 1.100 shadows 1.050 textures 1.000 rooms 1.050 steps 0.900 whole 1.000 draws 1.100 all 1.030"
        assertEquals("m", DriverChoice.compare(output(slower), "m"))
        assertEquals("d", DriverChoice.compare(output(slower), "sd"))
        // As fast as before is no reason to go back.
        assertEquals("", DriverChoice.compare(output("steps 1.010 draws 1.000 all 1.000"), "sd"))
    }

    @Test
    fun joinsOnlyTheGroupsThatGetFaster() {
        fun joined(light: String, heavy: String, wrong: String = "") =
            DriverChoice.compare(output("textures $light rooms $light steps $light fog $heavy draws 1.000", wrong), "wx")
        assertEquals("", joined("0.700", "0.600"))
        assertEquals("x", joined("0.700", "1.200"))
        assertEquals("wx", joined("1.100", "1.200"))
        // A wrong place in one of them speaks against both.
        assertEquals("wx", joined("0.700", "0.600", "fog: 40 of 2621440 bytes differ, 2000000 filled"))
        assertEquals(DriverChoice.WAYS.toSet(), DriverChoice.QUESTIONS.joinToString("").toSet())
    }

    @Test
    fun neverKeepsAWrongWay() {
        val fast = "pictures 0.500 shadows 0.500 textures 0.500 rooms 0.500 steps 0.500 draws 0.500 all 0.500"
        assertEquals("d", DriverChoice.compare(output(fast, "draws: 12 of 1048576 bytes differ, 900000 filled"), "sd"))
        assertEquals("s", DriverChoice.compare(output(fast, "rooms: 1 of 8388608 bytes differ, 8000000 filled"), "sd"))
        assertEquals("m", DriverChoice.compare(output(fast, "steps: 4 of 2621440 bytes differ, 2000000 filled"), "m"))
        // The test did not get to its end.
        assertEquals("sd", DriverChoice.compare("screen=1920x1080\ndirectx11=failed 80004005\n", "sd"))
        assertEquals("m", DriverChoice.compare("", "m"))
    }

    @Test
    fun survivesBeingWritten() {
        val choice = DriverChoice("64", "0.98", "d", DriverChoice.summary(output("steps 1.000")))
        assertEquals(choice, DriverChoice.read(choice.write()))
        assertEquals("own, rows of 64 bytes, reading them takes 0.98, old ways: d, pictures 900.0/990.0 steps 14.1/15.4 draws 1.6/1.7 side by side 0.91/0.93", choice.describe())
        assertEquals(DriverChoice("256"), DriverChoice.read(DriverChoice("256").write()))
        assertEquals("older", DriverChoice.read("older").rows)
        assertEquals("no times", DriverChoice.summary("nothing"))
    }
}
