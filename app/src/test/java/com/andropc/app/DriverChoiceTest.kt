package com.andropc.app

import com.andropc.app.engine.DriverChoice
import org.junit.Assert.assertEquals
import org.junit.Test

class DriverChoiceTest {
    private fun output(ratios: String, wrong: String = "") = """
        Playcrest: device 1 old memory 0 pages 0 wide 0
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
        assertEquals("m", DriverChoice.compare(output("pictures 0.900 1.080 steps 0.920 1.050"), "m"))
        // Only what a way can change counts for it.
        assertEquals("", DriverChoice.compare(output("steps 0.960 0.960 whole 0.800 0.790 rooms 0.890 0.900 atlas 1.300 1.300"), "w"))
        assertEquals(DriverChoice.WAYS.toSet(), DriverChoice.QUESTIONS.joinToString("").toSet())
    }

    /** What the test of 0.9.0 measured on a Galaxy S24 Ultra, as if it had been the same both times. */
    @Test
    fun decidesRightForTheTestPhone() {
        fun twice(vararg ratios: Pair<String, Double>) = output(ratios.joinToString(" ") { (name, ratio) -> "$name $ratio $ratio" })
        assertEquals("", DriverChoice.compare(twice("textures" to 1.019, "rooms" to 0.894, "steps" to 0.961, "whole" to 0.799), "w"))
    }

    @Test
    fun neverUsesAWrongWay() {
        val fast = "steps 0.500 0.500 rooms 0.500 0.500 near 0.500 0.500"
        assertEquals("w", DriverChoice.compare(output(fast, "rooms: 1 of 8388608 bytes differ, 8000000 filled"), "w"))
        assertEquals("p", DriverChoice.compare(output(fast, "near: 4 of 5242880 bytes differ, 5000000 filled"), "p"))
        // The test did not get to its end, or says only half.
        assertEquals("m", DriverChoice.compare("screen=1920x1080\ndirectx11=failed 80004005\n", "m"))
        assertEquals("m", DriverChoice.compare("", "m"))
        assertEquals("m", DriverChoice.compare(output("steps 0.500 near 0.500"), "m"))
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
}
