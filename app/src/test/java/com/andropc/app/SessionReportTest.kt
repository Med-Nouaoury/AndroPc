package com.andropc.app

import com.andropc.app.play.GraphicsMemory
import com.andropc.app.play.sessionTable
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class SessionReportTest {
    private val names = "second,pictures,between,cpu,chip,clock,headroom,battery,watts,limit,shading,free,swap,graphics,fetched"

    @Test
    fun sumsUpEveryMinute() {
        // One good minute, then a slow one in which the memory runs out.
        val lines = listOf("# app 0.8.2, rows 600", names) +
            (0 until 60).map { "$it,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10" } +
            (60 until 120).map { "$it,${if (it % 2 == 0) 20 else 24},0,25,99,700,,35,,30,1,${600 - it},100,${2500 + it},5000" }
        val report = sessionTable(lines).lines()
        assertEquals("app 0.8.2, rows 600", report[0])
        assertEquals("120 s of play, 26 pictures, 50% of it below 28", report[1])
        assertEquals(report[2].split(' ').size, report[3].split(' ').size)
        assertEquals("0 30 30 0 20 90 900 30 9.0 30 0 3000 2000 2500 10", report[3])
        // Without power, because the phone was plugged in.
        assertEquals("1 22 20 100 25 99 700 35 - 30 1 481 100 2619 5000", report[4])
        assertEquals("119: 24 481 100 2619 5000", report.last())
        assertEquals(12, report.dropWhile { !it.startsWith("last seconds") }.size - 1)
    }

    @Test
    fun staysShortAndTakesOlderFiles() {
        // Three hours, written before memory was recorded, with a last line that was cut off.
        val lines = listOf(names.substringBefore(",free")) + (0 until 10_800).map { "$it,30,30,20,90,900,0.50,30,9.00,30,0" } + "10800,3"
        val report = sessionTable(lines).lines()
        assertTrue("${report.size} lines", report.size <= 45)
        assertTrue(report[2], report[2].endsWith(" - - - -"))
        assertEquals("nothing recorded", sessionTable(emptyList()))
        assertEquals("a\nnothing recorded", sessionTable(listOf("# a", names)))
    }

    /** What DXVK says is written between the seconds, and shown above the table. */
    @Test
    fun tellsWhatTheGraphicsMemoryIsFor() {
        val lines = listOf("# a", names, "0,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10", "# graphics memory after 1 s: taken 2560", "1,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10")
        val report = sessionTable(lines).lines()
        assertEquals(listOf("a", "graphics memory after 1 s: taken 2560", "2 s of play, 30 pictures, 0% of it below 28"), report.take(3))
        GraphicsMemory.read("info:  Playcrest memory: taken 512 used 400")
        assertEquals(" taken 512 used 400", GraphicsMemory.said)
    }
}
