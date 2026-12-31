package com.andropc.app

import com.andropc.app.plan.Problem
import com.andropc.app.play.Attempt
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.Driver
import com.andropc.app.play.Conductor
import com.andropc.app.play.GraphicsCard
import com.andropc.app.play.LearnedStore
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
    private val again = Attempt(repeated = true)
    private fun next(problem: Problem?, last: Attempt = usual, options: PlayOptions = PlayOptions(), is64Bit: Boolean = false, canInstall: Boolean = true, newWays: Boolean = false, known: Set<AutoSetting> = emptySet()) =
        Recovery.next(problem, last, options, is64Bit, otherDriver(last, options, newWays), known) { canInstall }

    /** As Windows.otherDriver. */
    private fun otherDriver(last: Attempt, options: PlayOptions, newWays: Boolean) = when {
        options.driver != Driver.AUTOMATIC || AutoSetting.OTHER_DRIVER in last.auto -> null
        newWays && AutoSetting.KNOWN_WAYS !in last.auto -> AutoSetting.KNOWN_WAYS
        else -> AutoSetting.OTHER_DRIVER
    }

    /** What the phone's small test did not notice may only be one of the new ways, so the driver itself stays at first. */
    @Test
    fun leavesOutTheNewWaysBeforeTheDriver() {
        val known = next(Problem.Crash("a.exe"), again, newWays = true)!!
        assertEquals(setOf(AutoSetting.KNOWN_WAYS), known.auto)
        val other = next(Problem.Crash("a.exe"), known, newWays = true)!!
        assertEquals(setOf(AutoSetting.KNOWN_WAYS, AutoSetting.OTHER_DRIVER), other.auto)
        assertEquals(other.auto + AutoSetting.CAREFUL, next(Problem.Crash("a.exe"), other, newWays = true)!!.auto)
        // Where the ready-made driver runs already, there is no other one to try.
        assertEquals(setOf(AutoSetting.CAREFUL), Recovery.next(Problem.Crash("a.exe"), again, PlayOptions(), false, null) { true }!!.auto)
    }

    @Test
    fun hasOneAnswerForEachReason() {
        assertEquals(again, next(Problem.Crash("a.exe")))
        assertEquals(again.copy(auto = setOf(AutoSetting.OTHER_DRIVER)), next(Problem.Crash("a.exe"), again))
        assertEquals(again.copy(auto = setOf(AutoSetting.CAREFUL)), next(Problem.Crash("a.exe"), again, PlayOptions(driver = Driver.OLDER)))
        assertEquals(Attempt(setOf(AutoSetting.OTHER_LAYER)), next(Problem.NoGraphics(false)))
        assertEquals(Attempt(libraries = setOf("openal32.dll")), next(Problem.MissingLibraries(setOf("openal32.dll"))))
        for (problem in listOf(null, Problem.NoGraphics(true), Problem.MissingFunction("a.dll.B"))) assertNull(next(problem))
        assertNull(next(Problem.MissingLibraries(setOf("own.dll")), canInstall = false))
    }

    /** A game that does not like what it found gets a larger screen, then another card, and then the player its words. */
    @Test
    fun answersAGameThatRefuses() {
        val heavy = setOf(AutoSetting.HEAVY_GAME)
        val screen = next(Problem.Refused, known = heavy)!!
        assertEquals(Attempt(setOf(AutoSetting.PC_SCREEN), explains = true), screen)
        assertEquals(720, PlayOptions().rowsWith(heavy + screen.auto))
        val card = next(Problem.Refused, screen, known = heavy)!!
        assertEquals(setOf(AutoSetting.PC_CARD), card.auto)
        assertNull(next(Problem.Refused, card, known = heavy))
        // Said late or after pictures, it was not the reason.
        assertEquals(listOf(true, true, false, false), listOf(0 to 40L, 2 to 299L, 3 to 40L, 0 to 300L).map { (pictures, seconds) -> Recovery.believes(Problem.Refused, pictures, seconds) })
        assertTrue(Recovery.believes(Problem.Crash(null), 90, 3000) && Recovery.believes(null, 0, 0))
        // The screen was large enough, or the player has chosen it. So has the player the card.
        val alone = Attempt(setOf(AutoSetting.PC_CARD), explains = true)
        assertEquals(alone, next(Problem.Refused))
        assertEquals(alone, next(Problem.Refused, options = PlayOptions(rows = 600), known = heavy))
        assertNull(next(Problem.Refused, options = PlayOptions(rows = 600, card = GraphicsCard.NVIDIA), known = heavy))
        assertEquals(setOf(AutoSetting.PC_SCREEN), next(Problem.Refused, options = PlayOptions(card = GraphicsCard.NVIDIA), known = heavy)!!.auto)
    }

    /** Only 64-bit programs have a second translator, and only after the careful way did not help or was not possible. */
    @Test
    fun changesTheTranslatorLast() {
        val again = again.copy(auto = setOf(AutoSetting.OTHER_DRIVER))
        val careful = next(Problem.Crash("a.exe"), again, is64Bit = true)!!
        assertEquals(setOf(AutoSetting.OTHER_DRIVER, AutoSetting.CAREFUL), careful.auto)
        val other = next(Problem.Crash("a.exe"), careful, is64Bit = true)!!
        assertEquals(careful.auto + AutoSetting.OTHER_TRANSLATOR, other.auto)
        assertNull(next(Problem.Crash("a.exe"), other, is64Bit = true))
        assertNull(next(Problem.Crash("a.exe"), careful))
        assertEquals(again.auto + AutoSetting.OTHER_TRANSLATOR, next(Problem.Crash("a.exe"), again, PlayOptions(translation = Translation.FAST), is64Bit = true)!!.auto)
    }

    /** Whatever goes wrong, a game does not start again and again. */
    @Test
    fun comesToAnEnd() {
        val problems = listOf(Problem.Crash(null), Problem.NoGraphics(false), Problem.MissingLibraries(setOf("a.dll")), Problem.Refused)
        for (first in problems) for (second in problems) for (third in problems) {
            var attempt: Attempt? = usual
            val seen = mutableSetOf<Attempt>()
            for (i in 0..9) {
                attempt = next(listOf(first, second, third)[i % 3], attempt!!, newWays = true, known = setOf(AutoSetting.HEAVY_GAME)) ?: break
                assertTrue(seen.add(attempt))
            }
            assertTrue(seen.size <= 6)
        }
        assertNull(next(Problem.Crash(null), again.copy(auto = setOf(AutoSetting.OTHER_DRIVER, AutoSetting.CAREFUL))))
    }

    private fun after(
        seconds: Int, pictures: Int, chip: Int?, options: PlayOptions = PlayOptions(), known: Set<AutoSetting> = emptySet(), learned: AutoSetting? = null,
        conductor: Conductor = Conductor(),
    ) = Recovery.pictureAfter(SessionSpeed().apply { repeat(seconds) { add(pictures, chip) } }, options, known, learned, conductor)

    @Test
    fun drawsFewerPixelsAfterASlowSession() {
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 37, 97))
        assertEquals(AutoSetting.FEWEST_PIXELS, after(300, 21, 97))
        assertEquals(AutoSetting.FEWEST_PIXELS, after(300, 37, 97, learned = AutoSetting.FEWER_PIXELS))
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 25, 97, PlayOptions(speedLimit = 40)))
        // One session on a Galaxy S24 Ultra: loading and shaders in between, so 87% on average.
        val mixed = SessionSpeed().apply { repeat(35) { add(20, 65) }; repeat(178) { add(21, 92) } }
        assertEquals(AutoSetting.FEWEST_PIXELS, Recovery.pictureAfter(mixed, PlayOptions(), emptySet(), null, Conductor()))
        // Too short, fast enough, held back by the processor, unknown, chosen by the player, more than 60 wanted.
        val not = listOf(
            after(60, 37, 97), after(300, 52, 97), after(300, 24, 70), after(300, 37, null), after(300, 37, 97, PlayOptions(rows = 900)),
            after(300, 50, 97, PlayOptions(speedLimit = 120)),
        )
        not.forEach(::assertNull)
    }

    /** A game that is held at 30 is not slow, so its picture stays. Only one that cannot be held there gets a smaller one. */
    @Test
    fun leavesAHeldGameAlone() {
        val held = Conductor(setOf(AutoSetting.STEADY))
        assertNull(after(300, 30, 85, conductor = held))
        assertNull(after(300, 30, 30, known = setOf(AutoSetting.HEAVY_GAME), conductor = held))
        repeat(100) { held.step(1.0, 20, 99, canShade = false) }
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 20, 99, conductor = held))
        assertEquals(AutoSetting.FEWEST_PIXELS, after(300, 20, 99, learned = AutoSetting.FEWER_PIXELS, conductor = held))
        assertNull(after(300, 20, 99, PlayOptions(rows = 900), conductor = held))
    }

    @Test
    fun drawsMorePixelsWhenTheChipHasTimeLeft() {
        val heavy = setOf(AutoSetting.HEAVY_GAME)
        assertEquals(AutoSetting.MORE_PIXELS, after(300, 59, 40, known = heavy))
        assertEquals(AutoSetting.MOST_PIXELS, after(300, 59, 40, known = heavy, learned = AutoSetting.MORE_PIXELS))
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 59, 40, learned = AutoSetting.FEWEST_PIXELS))
        assertNull(after(300, 59, 40, learned = AutoSetting.FEWER_PIXELS))
        // Never more than usual, and not when the larger picture would be too much.
        assertNull(after(300, 60, 10))
        assertEquals(AutoSetting.FEWER_PIXELS, after(300, 59, 60, learned = AutoSetting.FEWER_PIXELS))
    }

    /** With 720 rows at least there are two sizes, so one step up is enough, and none down. */
    @Test
    fun knowsTheSizesOfAPcScreen() {
        val known = setOf(AutoSetting.HEAVY_GAME, AutoSetting.PC_SCREEN)
        assertEquals(AutoSetting.MOST_PIXELS, after(300, 59, 40, known = known))
        assertEquals(900, PlayOptions().rowsWith(known + AutoSetting.MOST_PIXELS))
        assertNull(after(300, 21, 97, known = known))
        assertEquals(AutoSetting.MORE_PIXELS, after(300, 21, 97, known = known, learned = AutoSetting.MOST_PIXELS))
    }

    @Test
    fun leavesThePlayersTranslationAlone() {
        for (translation in Translation.entries.filter { it != Translation.BALANCED }) {
            assertNull(next(Problem.Crash(null), again, PlayOptions(translation = translation, driver = Driver.OLDER)))
        }
        val careful = PlayOptions().environment(setOf(AutoSetting.CAREFUL, AutoSetting.MADE_CODE))
        assertEquals(PlayOptions(translation = Translation.SAFE).environment(), careful)
    }

    @Test
    fun `an update keeps only what the app takes back by itself`() {
        val text = "21 STEADY LIGHTER FULL_SHADING CAREFUL OTHER_LAYER FEWER_PIXELS GONE"
        assertEquals(
            setOf(AutoSetting.STEADY, AutoSetting.LIGHTER, AutoSetting.FULL_SHADING, AutoSetting.CAREFUL, AutoSetting.OTHER_LAYER, AutoSetting.FEWER_PIXELS),
            LearnedStore.read(text, "21"),
        )
        assertEquals(setOf(AutoSetting.STEADY, AutoSetting.LIGHTER, AutoSetting.FEWER_PIXELS), LearnedStore.read(text, "22"))
        assertEquals(emptySet<AutoSetting>(), LearnedStore.read("21", "22"))
    }

    /** An update of the app does not make the game run out of memory again to learn it. */
    @Test
    fun takesLessMemoryEachTimeAndroidClosesTheGame() {
        val ways = listOf(AutoSetting.SMALLER_TEXTURES to AutoSetting.SMALLEST_TEXTURES)
        val once = Recovery.afterClosing(setOf(AutoSetting.STEADY), ways)
        assertEquals(setOf(AutoSetting.STEADY, AutoSetting.SMALLER_TEXTURES), once)
        val twice = Recovery.afterClosing(once, ways)
        assertEquals(setOf(AutoSetting.STEADY, AutoSetting.SMALLEST_TEXTURES), twice)
        assertEquals(twice, Recovery.afterClosing(twice, ways))
        assertEquals(setOf(AutoSetting.SMALLER_TEXTURES), LearnedStore.read("23 CAREFUL SMALLER_TEXTURES", "24"))
        val both = ways + (AutoSetting.LESS_MEMORY to AutoSetting.LEAST_MEMORY)
        assertEquals(setOf(AutoSetting.SMALLEST_TEXTURES, AutoSetting.LESS_MEMORY), Recovery.afterClosing(setOf(AutoSetting.SMALLER_TEXTURES), both))
        val lasting = "35 LESS_MEMORY LEAST_MEMORY LARGE_LISTS LARGE_BUFFERS PC_SCREEN PC_CARD"
        assertEquals(6, LearnedStore.read(lasting, "36").size)
    }
}
