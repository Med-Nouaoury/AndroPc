package com.andropc.app

import com.andropc.app.play.ChipSum
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ChipSumTest {
    /** One picture that begins at this [ms], as Turnip writes it: 40 ms of drawing in tiles with a part of it inside, and 20 of calculation. */
    private fun picture(ms: Long) = """
        0,1,${ms}000000,start_cmd_buffer,appName=x, ctx=1
        0,1,${ms}000000,start_render_pass,command_buffer_handle=5, width=1066, height=600, attachment_count=3, numberOfBins=6, ctx=1
        0,1,${ms + 5}000000,start_binning_ib,ctx=1
        0,1,${ms + 9}000000,end_binning_ib,ctx=1
        0,1,${ms + 40}000000,end_render_pass,tiledRender=true, forceRenderModeReason=, drawCount=700, avgPerSampleBandwidth=8, ctx=1
        0,1,${ms + 40}000000,start_compute,indirect=0, unaligned=0, local_size_x=8, local_size_y=8, local_size_z=1, num_groups_x=134, num_groups_y=75, num_groups_z=1, cs_sha1=0123456789abcdef, ctx=1
        0,1,${ms + 60}000000,end_compute,ctx=1
        0,1,${ms + 60}000000,end_cmd_buffer,renderpasses=1, dispatches=1, ctx=1
    """.trimIndent().lines()

    @Test
    fun sumsUpWhatTakesTheTime() {
        val sum = ChipSum()
        assertFalse(sum.add("frame,batch,time_ns,event,"))
        assertFalse(sum.add("half of a li"))
        assertNull(sum.take(100))
        for (i in 0 until 10) picture(1000L + i * 100).forEach { assertFalse(sum.add(it)) }
        assertEquals(
            " 10 pictures, 60.0 ms for each, 63% of the time; render_pass 66.7% compute 33.3%; " +
                "render_pass 1066x600 a3 tiled 66.7% 1.0x 700 draws; compute 01234567 134x75x1 33.3% 1.0x",
            sum.take(110),
        )
        // After a minute it is time to tell.
        picture(1000).forEach { sum.add(it) }
        assertTrue(picture(61_100).any { sum.add(it) })
    }

    @Test
    fun leavesOutMixedLines() {
        val sum = ChipSum()
        sum.take(0)
        assertFalse(sum.add("0,1,99000000000,end_compute,ctx=1"))
        sum.add("0,1,5000000,start_compute,cs_sha1=01234567, ctx=1")
        sum.add("0,1,99000000000,end_compute,ctx=1")
        assertNull(sum.take(5))
    }
}
