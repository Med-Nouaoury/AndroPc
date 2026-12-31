package com.andropc.app

import com.andropc.app.engine.ProgramRun
import com.andropc.app.engine.ownMemoryIn
import com.andropc.app.engine.readIn
import com.andropc.app.engine.waitIn
import com.andropc.app.play.GraphicsMemory
import com.andropc.app.play.PlacedMemory
import com.andropc.app.play.Presses
import com.andropc.app.play.LargestMemory
import com.andropc.app.play.LaterMemory
import com.andropc.app.play.SleepingMemory
import com.andropc.app.play.megabytesIn
import com.andropc.app.play.sessionTable
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class SessionReportTest {
    private val names = "second,pictures,between,cpu,chip,clock,headroom,battery,watts,limit,shading,free,swap,graphics,fetched,own,packed,reserved"

    @Test
    fun sumsUpEveryMinute() {
        // One good minute, then a slow one in which the memory runs out.
        val lines = listOf("# app 0.8.2, rows 600", names) +
            (0 until 60).map { "$it,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10,2900,900,512" } +
            (60 until 120).map { "$it,${if (it % 2 == 0) 20 else 24},0,25,99,700,,35,,30,1,${600 - it},100,${2500 + it},5000,${3000 + it},1400,512" }
        val report = sessionTable(lines).lines()
        assertEquals("app 0.8.2, rows 600", report[0])
        assertEquals("120 s with pictures, 26 per second, 50% of it below 28, 100% below 38", report[1])
        assertEquals(report[2].split(' ').size, report[3].split(' ').size)
        assertEquals("0 30 30 0 20 90 900 50 30 9.0 30 0 3000 2000 2500 10 2900 900 512 - - - - -", report[3])
        // Without power, because the phone was plugged in.
        assertEquals("1 22 20 100 25 99 700 - 35 - 30 1 481 100 2619 5000 3119 1400 512 - - - - -", report[4])
        assertEquals("119: 24 481 100 2619 5000 3119 1400", report.last())
        assertEquals(12, report.dropWhile { !it.startsWith("last seconds") }.size - 1)
    }

    @Test
    fun staysShortAndTakesOlderFiles() {
        // Three hours, written before memory was recorded, with a last line that was cut off.
        val lines = listOf(names.substringBefore(",free")) + (0 until 10_800).map { "$it,30,30,20,90,900,0.50,30,9.00,30,0" } + "10800,3"
        val report = sessionTable(lines).lines()
        assertTrue("${report.size} lines", report.size <= 45)
        assertTrue(report[2], report[2].endsWith(" - - - - - - - - -"))
        assertEquals("nothing recorded", sessionTable(emptyList()))
        assertEquals("a\nnothing recorded", sessionTable(listOf("# a", names)))
    }

    /** On 2026-12-30 a game stayed in its loading screen, and the report looked as if somebody had played it. */
    @Test
    fun tellsLoadingFromPlaying() {
        fun report(presses: (Int) -> Int) = sessionTable(listOf("# a", "$names,presses,read,stored") + (0 until 120).map { "$it,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10,2900,900,512,${presses(it)},2.5,30.5" }).lines()
        assertTrue("nothing was pressed: perhaps nobody played yet" in report { 0 })
        val played = report { if (it in 70..80) 2 else 0 }
        assertTrue(played.joinToString("\n"), "22 presses in 11 of these seconds, from 70 s to 80 s" in played)
        assertTrue(played.single { it.startsWith("0 30") }.endsWith(" 512 0 2.5 30.5 - -"))
        assertTrue(played.single { it.startsWith("1 30") }.endsWith(" 512 22 2.5 30.5 - -"))
        assertEquals(1500L, readIn("rchar: 1500\nwchar: 20\nread_bytes: 4096\n"))
        assertEquals(4096L, readIn("rchar: 1500\nwchar: 20\nread_bytes: 4096\n", "read_bytes"))
        assertEquals(0L, readIn(""))
        Presses.take()
        listOf(true, false, true).forEach(Presses::add)
        assertEquals(2, Presses.take())
        assertEquals(0, Presses.take())
    }

    /** What DXVK says is written between the seconds, and shown above the table. */
    @Test
    fun tellsWhatTheGraphicsMemoryIsFor() {
        val lines = listOf("# a", names, "0,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10", "# graphics memory after 1 s: taken 2560", "1,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10")
        val report = sessionTable(lines).lines()
        assertEquals(listOf("a", "graphics memory after 1 s: taken 2560", "2 s with pictures, 30 per second, 0% of it below 28, 100% below 38"), report.take(3))
        GraphicsMemory.read("info:  Playcrest memory: taken 512 used 400")
        assertEquals(" taken 512 used 400", GraphicsMemory.said)
        SleepingMemory.read("Playcrest aside: moved 640 refused 2")
        SleepingMemory.read("info:  Playcrest memory: taken 512 used 400")
        assertEquals(" moved 640 refused 2", SleepingMemory.said)
        PlacedMemory.read("info:vkd3d-proton: Playcrest placed: 4096 0/0 2048 512/90 1024 300/200")
        assertEquals(" 4096 0/0 2048 512/90 1024 300/200", PlacedMemory.said)
        PlacedMemory.forget()
        LargestMemory.read("info:vkd3d-proton: Playcrest groups: 1024x1024x1/11 f98 g20-0 374/681/650; buffer39MB g4 546/14/0;")
        assertEquals(" 1024x1024x1/11 f98 g20-0 374/681/650; buffer39MB g4 546/14/0;", LargestMemory.said)
        LargestMemory.forget()
        val long = sessionTable(lines + (1..5).map { "# largest memory after $it s: 1" }).lines().filter { it.startsWith("largest") }
        assertEquals(listOf("largest memory after 4 s: 1", "largest memory after 5 s: 1"), long)
        LaterMemory.read("Playcrest later: given 131 of 1408 MB")
        assertEquals(" given 131 of 1408 MB", LaterMemory.said)
        LaterMemory.forget()
        assertEquals(null, LaterMemory.said)
    }

    @Test
    fun readsHowLongAThreadWaited() {
        assertEquals(2_000_000_000L, waitIn("523456789 2000000000 4123\n"))
        assertEquals(0L, waitIn(""))
    }

    /** Up to 0.9.10 they were not written down. */
    @Test
    fun showsHowLongTheGameWaitedForACore() {
        val seconds = listOf("100,100", "500,66").mapIndexed { i, end -> "$i,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10,1,1,1,0,1.0,1.0,$end" }
        val table = sessionTable(listOf("# a", "$names,presses,read,stored,waits,cores") + seconds).lines()
        val row = table[table.indexOfFirst { it.startsWith("min ") } + 1]
        assertTrue(table.first { it.startsWith("min ") }.endsWith(" waits cores"))
        assertTrue(row, row.endsWith(" 300 66"))
        assertTrue(sessionTable(listOf("# a", names, "0,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10,1,1,1")).contains(" - -\n"))
    }

    @Test
    fun readsTheGamesOwnMemory() {
        val status = "Name:\tGoW.exe\nVmRSS:\t 2000000 kB\nRssAnon:\t 1000000 kB\nRssFile:\t 5000 kB\nVmSwap:\t 3900000 kB\n"
        assertEquals(4_900_000L, ownMemoryIn(status))
        assertEquals(0L, ownMemoryIn("Name:\tkernel\n"))
        assertEquals(listOf(857, null), megabytesIn("SwapFree: 14372048 kB\nzram0:            878624 kB\n", listOf("zram0", "RbinCached")).map { it?.minus(1) })
    }

    /** Written twice a minute, but a message has to stay readable. */
    @Test
    fun showsOnlySomeOfTheMemoryLines() {
        val lines = listOf("# a", names) + (0..9).flatMap { listOf("$it,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10,1,1,1", "# graphics memory after $it s: taken $it") }
        assertEquals(listOf(0, 7, 8, 9).map { "graphics memory after $it s: taken $it" }, sessionTable(lines).lines().filter { it.startsWith("graphics") })
        val told = lines.map { it.replace("# graphics memory", "# told memory") }
        assertEquals(4, sessionTable(told).lines().count { it.startsWith("told memory") })
    }

    @Test
    fun trustsMovedMemoryOnlyIfSomeWasMoved() {
        val moved = "Playcrest aside: moved 88 refused 40 file 95 packed 0 borders 20 waits 5\n"
        assertTrue(SleepingMemory.works(ProgramRun(0, 5000, moved + "memory in use=ok\nresult=ok\n")))
        assertFalse("nothing was tested", SleepingMemory.works(ProgramRun(0, 5000, "memory in use=ok\nresult=ok\n")))
        assertFalse("nothing was tested", SleepingMemory.works(ProgramRun(0, 5000, moved.replace("88", "0") + "result=ok\n")))
        assertFalse("a byte was wrong", SleepingMemory.works(ProgramRun(1, 5000, moved + "memory in use=failed\nresult=failed\n")))
        assertFalse("it crashed", SleepingMemory.works(ProgramRun(5, 5000, moved)))
        assertFalse("it hung", SleepingMemory.works(ProgramRun(null, 40000, moved)))
    }

    /** What happens before the first picture, or without any, and what the log complained about. */
    @Test
    fun tellsAboutAGameThatShowedNothing() {
        val waiting = (1..9).map { "# no picture yet after ${it * 10} s: processor 63% own ${it * 100}" }
        val messages = (1..40).map { "# message after $it s: err: number $it" }
        val again = "# started again after 41 s: it needs [LARGE_BUFFERS], now with Attempt(auto=[LARGE_BUFFERS])"
        val report = sessionTable(listOf("# a", names) + waiting.take(4) + again + waiting.drop(4) + messages).lines()
        assertTrue(again.removePrefix("# ") in report)
        assertEquals("a", report.first())
        assertEquals("nothing recorded", report.last())
        assertEquals(listOf(10, 70, 80, 90), report.filter { it.startsWith("no picture yet") }.map { it.substringAfter("after ").substringBefore(' ').toInt() })
        assertEquals((1..6) + (23..40), report.filter { it.startsWith("message") }.map { it.substringAfterLast(' ').toInt() })
    }

    @Test
    fun countsTheTimeWithoutPictures() {
        // One second is missing now and then because the clock runs on. Longer gaps are real.
        val seconds = (0..30) + (32..60) + (71..80) + (84..90)
        val report = sessionTable(listOf(names) + seconds.map { "$it,30,30,20,90,900,0.50,30,9.00,30,0,3000,2000,2500,10,2900,900,512" })
        assertTrue(report, report.contains("\nno picture in 13 s more, the longest time 10 s\n"))
    }

    @Test
    fun comparesWithTheStartBefore() {
        val file = """
            # app 0.9.14, PlayOptions(rows=600, sharp=false, shape=WIDE, speedLimit=60), automatic [HEAVY_GAME], learned [LEAST_MEMORY], driver: own
            second,pictures,free,swap,graphics
            # made room: 2900 to 4800 MB, held 3600, 5.2 s, enough
            # graphics memory after 39 s: DirectX 12, taken 2835
            10,60,3000,12000,900
            # graphics memory after 80 s: DirectX 12, taken 4109
            # placed memory after 80 s: 4096 0/0
            11,20,1200,11000,3600
            # ended after 90 s: by the player
        """.trimIndent().lines()
        val short = com.andropc.app.play.shortTable(file)
        assertEquals("app 0.9.14, rows=600, shape=WIDE, learned [LEAST_MEMORY]", short.lines().first())
        for (part in listOf("made room: 2900 to 4800 MB", "ended after 90 s", "taken 4109", "2 s with pictures", "min pictures lowest")) assertTrue(part, part in short)
        for (part in listOf("taken 2835", "placed memory", "last seconds")) assertTrue(part, part !in short)
    }
}
