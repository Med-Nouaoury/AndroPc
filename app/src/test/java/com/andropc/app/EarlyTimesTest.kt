package com.andropc.app

import com.andropc.app.engine.EarlyTimes
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class EarlyTimesTest {
    private val old = EarlyTimes(4.0, 6.0, 1.0, 1.5)

    @Test
    fun `reads the line of the test program`() {
        val times = EarlyTimes.read("sampler=ok\nearly: step 6.632 with a sampler 6.554 draw 0.106 with a sampler 0.108\nresult=ok")
        assertEquals(EarlyTimes(6.632, 6.554, 0.106, 0.108), times)
        assertNull(EarlyTimes.read("result=failed"))
        assertNull(EarlyTimes.read("early: step 0.000 with a sampler 1.000 draw 1.000 with a sampler 1.000"))
    }

    @Test
    fun `a chip that ran slower meanwhile does not count`() {
        // Everything took twice as long, and with a sampler a third less than before.
        assertEquals("1 steps 0.67 draws 0.67", EarlyTimes(8.0, 8.0, 2.0, 2.0).comparedWith(old).toString())
        assertEquals("1 steps 1.00 draws 1.00", EarlyTimes(8.0, 12.0, 2.0, 3.0).comparedWith(old).toString())
    }

    @Test
    fun `the old way stays when it is faster`() {
        val worse = EarlyTimes(4.0, 6.6, 1.0, 1.5).comparedWith(old)
        assertFalse(worse.better)
        assertEquals("0 steps 1.10 draws 1.00", worse.toString())
        assertTrue(EarlyTimes(4.0, 6.1, 1.0, 1.51).comparedWith(old).better)
    }
}
