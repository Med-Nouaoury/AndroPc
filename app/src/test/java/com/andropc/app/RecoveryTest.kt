package com.andropc.app

import com.andropc.app.plan.Problem
import com.andropc.app.play.Attempt
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Recovery
import com.andropc.app.play.SessionSpeed
import com.andropc.app.play.Translation
import org.junit.Assert.assertEquals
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

    private fun after(
        seconds: Int, pictures: Int, chip: Int?, options: PlayOptions = PlayOptions(), known: Set<AutoSetting> = emptySet(), learned: AutoSetting? = null,
    ) = Recovery.pictureAfter(SessionSpeed().apply { repeat(seconds) { add(pictures, chip) } }, options, known, learned)

    @Test
    fun drawsFewerPixelsAfterASlowSession() {
        val heavy = setOf(AutoSetting.HEAVY_GAME)
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 37, 97))
        assertEquals(AutoSetting.FEWEST_PIXELS, after(300, 21, 97))
        assertEquals(AutoSetting.FEWEST_PIXELS, after(300, 37, 97, learned = AutoSetting.FEWER_PIXELS))
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 25, 97, PlayOptions(speedLimit = 40)))
        // There is no size below the smallest.
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 21, 97, known = heavy))
        assertEquals(AutoSetting.FEWEST_PIXELS, after(300, 21, 97, learned = AutoSetting.FEWEST_PIXELS))
        assertNull(after(300, 21, 97, known = heavy + AutoSetting.SMALL_CHIP))
        // One session on a Galaxy S24 Ultra: loading and shaders in between, so 87% on average.
        val mixed = SessionSpeed().apply { repeat(35) { add(20, 65) }; repeat(178) { add(21, 92) } }
        assertEquals(AutoSetting.FEWEST_PIXELS, Recovery.pictureAfter(mixed, PlayOptions(), emptySet(), null))
        // Too short, fast enough, held back by the processor, unknown, chosen by the player, more than 60 wanted.
        val not = listOf(
            after(60, 37, 97), after(300, 52, 97), after(300, 24, 70), after(300, 37, null), after(300, 37, 97, PlayOptions(rows = 900)),
            after(300, 50, 97, PlayOptions(speedLimit = 120)),
        )
        not.forEach(::assertNull)
    }

    @Test
    fun drawsMorePixelsWhenTheChipHasTimeLeft() {
        val heavy = setOf(AutoSetting.HEAVY_GAME)
        assertEquals(AutoSetting.MORE_PIXELS, after(300, 59, 40, known = heavy))
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 59, 40, learned = AutoSetting.FEWEST_PIXELS))
        assertNull(after(300, 59, 40, learned = AutoSetting.FEWER_PIXELS))
        // Never more than usual, and not when the larger picture would be too much.
        assertNull(after(300, 60, 10))
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 59, 60, learned = AutoSetting.FEWER_PIXELS))
    }

    /** A game whose work grows with its pixels comes to rest at one size instead of changing at every start. */
    @Test
    fun settlesOnOneSize() {
        for (known in listOf(emptySet(), setOf(AutoSetting.HEAVY_GAME), setOf(AutoSetting.SMALL_CHIP, AutoSetting.HEAVY_GAME))) for (usual in 10..200 step 5) {
            var learned: AutoSetting? = null
            val seen = List(8) {
                val rows = PlayOptions().rowsWith(known + setOfNotNull(learned))
                val could = usual * 900.0 * 900 / (rows * rows)
                learned = after(300, minOf(60.0, could).toInt(), minOf(99.0, 6000 / could).toInt(), known = known, learned = learned)
                rows
            }
            assertEquals("$known $usual $seen", 1, seen.drop(4).toSet().size)
        }
    }

    @Test
    fun leavesThePlayersTranslationAlone() {
        for (translation in Translation.entries.filter { it != Translation.BALANCED }) assertNull(next(Problem.Crash(null), options = PlayOptions(translation = translation)))
        val careful = PlayOptions().environment(setOf(AutoSetting.CAREFUL, AutoSetting.MADE_CODE))
        assertEquals(PlayOptions(translation = Translation.SAFE).environment(), careful)
    }
}
