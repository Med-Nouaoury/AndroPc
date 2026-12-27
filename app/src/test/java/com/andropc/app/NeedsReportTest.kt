package com.andropc.app

import com.andropc.app.plan.GameKind
import com.andropc.app.plan.Need
import com.andropc.app.plan.NeedsReport
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class NeedsReportTest {
    private val output = """
        video, 32 bits
          MP4 with H.264=failed c00d36c4
        need video 32=failed (812 ms)
        need sound 32=ok (1375 ms)
        need something-new 32=ok (1 ms)
        result=ok
    """.trimIndent()

    @Test
    fun readsTheProgramsLines() =
        assertEquals(mapOf(Need.VIDEO to false, Need.SOUND to true), NeedsReport.ofProgram(output).works)

    @Test
    fun aNeedWorksOnlyWhenBothProgramsAgree() {
        val both = NeedsReport.ofProgram(output) + NeedsReport.ofProgram("need video 64=ok (9 ms)\nneed sound 64=ok (9 ms)\nneed vulkan 64=ok (9 ms)")
        assertEquals(mapOf(Need.VIDEO to false, Need.SOUND to true, Need.VULKAN to true), both.works)
    }

    @Test
    fun namesWhatAKindOfGameLacks() {
        val report = NeedsReport(Need.entries.associateWith { it != Need.VIDEO })
        assertEquals(listOf(Need.VIDEO), report.missing(GameKind.UNITY))
        assertEquals(emptyList<Need>(), report.missing(GameKind.GODOT))
        assertFalse(report.passed)
    }

    @Test
    fun whatWasNotCheckedCountsAsMissing() = assertEquals(GameKind.UNITY.needs.toList(), NeedsReport(emptyMap()).missing(GameKind.UNITY))

    @Test
    fun keepsAReport() {
        val report = NeedsReport(mapOf(Need.OPENGL to false, Need.TEXT to true))
        assertEquals(report, NeedsReport.read(report.write()))
        assertTrue(NeedsReport.read("").works.isEmpty())
    }

    @Test
    fun everyNeedBelongsToAKind() = assertEquals(Need.entries.toSet(), GameKind.entries.flatMap { it.needs.toList() }.toSet())
}
