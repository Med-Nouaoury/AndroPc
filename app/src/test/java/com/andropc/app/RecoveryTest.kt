package com.andropc.app

import com.andropc.app.plan.Problem
import com.andropc.app.play.Attempt
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Recovery
import com.andropc.app.play.SessionSpeed
import com.andropc.app.play.Translation
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class RecoveryTest {
    private val usual = Attempt()
    private fun next(problem: Problem?, last: Attempt = usual, options: PlayOptions = PlayOptions(), canInstall: Boolean = true) =
        Recovery.next(problem, last, options) { canInstall }

    @Test
    fun hasOneAnswerForEachReason() {
        assertEquals(Attempt(setOf(AutoSetting.CAREFUL)), next(Problem.Crash("a.exe")))
        assertEquals(Attempt(setOf(AutoSetting.OTHER_LAYER)), next(Problem.NoGraphics(false)))
        assertEquals(Attempt(libraries = setOf("openal32.dll")), next(Problem.MissingLibraries(setOf("openal32.dll"))))
        for (problem in listOf(null, Problem.NoGraphics(true), Problem.MissingFunction("a.dll.B"))) assertNull(next(problem))
        assertNull(next(Problem.MissingLibraries(setOf("own.dll")), canInstall = false))
    }

    /** Whatever goes wrong, a game does not start again and again. */
    @Test
    fun comesToAnEnd() {
        val problems = listOf(Problem.Crash(null), Problem.NoGraphics(false), Problem.MissingLibraries(setOf("a.dll")))
        for (first in problems) for (second in problems) for (third in problems) {
            var attempt: Attempt? = usual
            val seen = mutableSetOf<Attempt>()
            for (i in 0..9) {
                attempt = next(listOf(first, second, third)[i % 3], attempt!!) ?: break
                assertTrue(seen.add(attempt))
            }
            assertTrue(seen.size <= 3)
        }
        assertNull(next(Problem.Crash(null), Attempt(setOf(AutoSetting.CAREFUL))))
    }

    @Test
    fun drawsFewerPixelsAfterALongSlowSession() {
        fun slow(seconds: Int, pictures: Int, chip: Int?, options: PlayOptions = PlayOptions()) =
            Recovery.needsFewerPixels(SessionSpeed().apply { repeat(seconds) { add(pictures, chip) } }, options)
        assertTrue(slow(300, 37, 97))
        assertTrue(slow(300, 25, 97, PlayOptions(speedLimit = 40)))
        // God of War on a Galaxy S24 Ultra: loading and shaders in between, so 87% on average.
        val mixed = SessionSpeed().apply { repeat(35) { add(20, 65) }; repeat(178) { add(21, 92) } }
        assertTrue(Recovery.needsFewerPixels(mixed, PlayOptions()))
        // Too short, fast enough, held back by the processor, unknown, chosen by the player.
        for (not in listOf(slow(60, 37, 97), slow(300, 52, 97), slow(300, 24, 70), slow(300, 37, null), slow(300, 37, 97, PlayOptions(rows = 900)))) assertFalse(not)
    }

    @Test
    fun leavesThePlayersTranslationAlone() {
        for (translation in Translation.entries.filter { it != Translation.BALANCED }) assertNull(next(Problem.Crash(null), options = PlayOptions(translation = translation)))
        val careful = PlayOptions().environment(setOf(AutoSetting.CAREFUL, AutoSetting.MADE_CODE))
        assertEquals(PlayOptions(translation = Translation.SAFE).environment(), careful)
    }
}
