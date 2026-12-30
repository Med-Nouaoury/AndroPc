package com.andropc.app

import com.andropc.app.play.AutoSetting
import com.andropc.app.play.Conductor
import com.andropc.app.play.Orders
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Recovery
import com.andropc.app.play.SessionSpeed
import com.andropc.app.play.Shading
import com.andropc.app.play.Trial
import java.util.Random
import kotlin.math.PI
import kotlin.math.exp
import kotlin.math.pow
import kotlin.math.sin
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * A phone and a game to conduct. What a picture costs changes like in recordings of GTA IV and God of War on a Galaxy S24 Ultra:
 * by about 13% around its average, slowly, and a little from second to second. Its graphics chip began at about 850 MHz there
 * and had to go down to 629 MHz after three minutes of full load.
 *
 * [work] is in millions of clock cycles for a picture, and [savings] what half and quarter shading save of it.
 */
private class Phone(var work: Double, val savings: List<Double> = listOf(0.0, 0.0), seed: Long, val processor: Double = 1000.0, val waves: Double = 0.1) {
    private val random = Random(seed)
    private var drift = 0.0
    private var heat = 0.0
    private var owed = 0.0
    private var time = random.nextDouble() * 100

    val clock get() = 890 - 270 * heat

    /** Returns the pictures shown in this step, and how busy the chip was. */
    fun run(seconds: Double, orders: Orders): Pair<Int, Int> {
        time += seconds
        val keeps = 0.93.pow(seconds)
        drift = drift * keeps + random.nextGaussian() * 0.10 * Math.sqrt(1 - keeps * keeps)
        val scene = waves * sin(2 * PI * time / 70)
        val saved = if (orders.shading == Shading.FULL) 0.0 else savings[orders.shading.ordinal - 1]
        val cost = work * exp(drift + scene + random.nextGaussian() * 0.04) * (1 - saved)
        val speed = minOf(if (orders.limit > 0) orders.limit.toDouble() else 60.0, clock / cost, processor)
        val busy = speed * cost / clock
        heat += (busy - heat) * (1 - exp(-seconds / 80))
        owed += speed * seconds
        return Pair(owed.toInt(), (busy * 100).toInt()).also { owed -= it.first }
    }
}

class ConductorTest {
    private class Session(val phone: Phone, val conductor: Conductor) {
        /** Of every second: its pictures, how busy the chip was, and what was ordered. */
        val seconds = mutableListOf<Triple<Int, Int, Orders>>()

        fun play(length: Int, conducted: Boolean = true, tells: Boolean = true) = apply {
            repeat(length) {
                var shown = 0
                var busy = 0
                repeat(4) {
                    val (pictures, chip) = phone.run(0.25, if (conducted) conductor.orders else Orders())
                    conductor.step(0.25, pictures, if (tells) chip else null, canShade = true)
                    shown += pictures
                    busy += chip
                }
                seconds += Triple(shown, busy / 4, conductor.orders)
            }
        }

        fun slow(from: Int = 0) = seconds.drop(from).count { it.first < 28 }.toDouble() / (seconds.size - from)
        val changes get() = seconds.map { it.third }.zipWithNext().count { (a, b) -> a.limit != b.limit }
        val speed get() = SessionSpeed().apply { this@Session.seconds.forEach { add(it.first, it.second) } }
    }

    private val none = Orders()

    @Test
    fun leavesFluentGamesAlone() {
        for (seed in 1L..20) for (work in listOf(4.0, 7.0, 10.0)) assertEquals("$seed $work", setOf(none), Session(Phone(work, seed = seed), Conductor()).play(600).seconds.map { it.third }.toSet())
        // The processor holds this one back. Work saved on the graphics chip would not help.
        for (seed in 1L..20) assertEquals(setOf(none), Session(Phone(12.0, seed = seed, processor = 22.0), Conductor()).play(600).seconds.map { it.third }.toSet())
    }

    /** A game that a phone can draw at 40, but not at 60, gets there and does not stay at 30. */
    @Test
    fun holdsAtFortyWhatCanDoIt() {
        for (work in listOf(12.5, 13.5, 14.5)) {
            val sessions = (1L..20).map { Session(Phone(work, seed = it), Conductor()).play(900) }
            val short = sessions.map { session -> session.seconds.drop(90).count { it.first < 38 } / 810.0 }.average()
            println("work $work: below 38 in %.0f%% of the time, held at ${sessions.map { it.conductor.hold }}, changes ${sessions.map { it.changes }}".format(short * 100))
            assertTrue("$work", short < 0.35 && sessions.count { it.conductor.hold != 30 } >= 17)
        }
        // What was too heavy yesterday may not be today: a better version of the app, or a cooler phone.
        val later = (1L..20).map { Session(Phone(11.0, seed = it), Conductor(setOf(AutoSetting.STEADY))).play(600) }
        assertTrue("${later.map { it.conductor.hold }}", later.all { it.conductor.hold != 30 })
    }

    /** A chip with little to do goes slower, so that it looks busy. The recorded case: 71% at 446 MHz, where it could do 637. */
    @Test
    fun seesTimeLeftBehindASlowClock() {
        fun after(seconds: Int, clock: Int?) = Conductor(setOf(AutoSetting.STEADY)).apply {
            repeat(20) { step(1.0, 25, 99, canShade = false, clock = clock?.let { 637 }) }
            repeat(seconds) { step(1.0, 30, 71, canShade = false, clock = clock) }
        }.hold
        assertEquals(30, after(30, 446))
        assertEquals(40, after(60, 446))
        assertEquals(30, after(600, null))
        assertEquals(30, after(600, 637))
    }

    /** Not every phone tells how busy its graphics chip is. A heavy scene must not hold the whole game back there, today and every day after. */
    @Test
    fun triesAgainWhereThePhoneTellsNothing() {
        val light = (1L..20).map { Session(Phone(7.0, seed = it), Conductor(setOf(AutoSetting.STEADY))).play(600, tells = false) }
        assertTrue("${light.map { it.conductor.hold }}", light.all { it.conductor.hold == 0 })
        // Too much for this phone. The tries become rare, and cost about nothing compared with a phone that tells.
        for (work in listOf(20.0, 25.0)) {
            val (told, untold) = listOf(true, false).map { tells -> (1L..20).map { Session(Phone(work, seed = it), Conductor()).play(1800, tells = tells) } }
            val (known, unknown) = listOf(told, untold).map { all -> all.map { it.slow() }.average() }
            println("work $work: slow %.0f%% with a known load, %.0f%% with an unknown one, changes ${untold.map { it.changes }}".format(known * 100, unknown * 100))
            assertTrue("$known $unknown", unknown < known + 0.03)
            assertTrue("${untold.map { it.changes }}", untold.all { it.changes <= 14 })
        }
        // The processor holds this one back. Nothing that is done for the chip may make it slower for long.
        val slowed = (1L..20).map { Session(Phone(5.0, seed = it, processor = 36.0), Conductor()).play(900, tells = false) }
        println("unknown load, processor at 36: ${slowed.map { s -> s.seconds.map { it.first }.average().toInt() }} pictures")
        assertTrue(slowed.all { it.conductor.learned.none { learned -> learned == AutoSetting.LIGHTER || learned == AutoSetting.LIGHTEST } })
    }

    /** What the user of a heavy game gets out of it in the first ten minutes, compared with a phone that is left to itself. */
    @Test
    fun keepsHeavyGamesAtThirtyInTheirFirstSession() {
        var before = 0.0
        var after = 0.0
        for (seed in 1L..40) {
            val gains = listOf(0.12, 0.2)
            before += Session(Phone(22.5, gains, seed), Conductor()).play(600, conducted = false).slow(from = 90) / 40
            after += Session(Phone(22.5, gains, seed), Conductor()).play(600).slow(from = 90) / 40
        }
        println("seconds below 28: $before without, $after with the conductor")
        for (work in listOf(18.0, 20.0, 22.5, 25.0, 28.0)) for (gains in listOf(listOf(0.0, 0.0), listOf(0.06, 0.1), listOf(0.12, 0.2))) {
            val alone = (1L..20).map { Session(Phone(work, gains, it), Conductor()).play(600, conducted = false) }
            val conducted = (1L..20).map { Session(Phone(work, gains, it), Conductor()).play(600) }
            println(
                "work $work, lighter shading saves $gains: slow %.0f%% alone, %.0f%% conducted; average speed %.1f and %.1f; clock at the end %.0f and %.0f MHz".format(
                    alone.map { it.slow(90) }.average() * 100, conducted.map { it.slow(90) }.average() * 100, alone.map { it.speed.average!! }.average(),
                    conducted.map { it.speed.average!! }.average(), alone.map { it.phone.clock }.average(), conducted.map { it.phone.clock }.average(),
                ),
            )
        }
        assertTrue("$before $after", before > 0.25 && after < 0.1)
    }

    @Test
    fun keepsLighterShadingOnlyWhenItHelps() {
        fun kept(savings: List<Double>) = (1L..100).count { seed ->
            Session(Phone(27.0, savings, seed), Conductor()).play(300).conductor.learned.any { it == AutoSetting.LIGHTER || it == AutoSetting.LIGHTEST }
        }
        val (useless, small, good) = listOf(listOf(0.0, 0.0), listOf(0.01, 0.02), listOf(0.1, 0.2)).map(::kept)
        println("of 100 games, lighter shading was kept in $useless that it does not help, $small that it helps by 1%, $good that it helps by 10%")
        assertTrue("$useless", useless <= 10)
        assertTrue("$small", small <= 20)
        assertTrue("$good", good >= 90)
    }

    @Test
    fun beginsWhereTheLastSessionEnded() {
        for (gains in listOf(listOf(0.0, 0.0), listOf(0.15, 0.25))) {
            val first = Session(Phone(27.0, gains, 5), Conductor()).play(400).conductor
            val second = Session(Phone(27.0, gains, 6), Conductor(first.learned))
            assertEquals(first.orders, second.conductor.orders)
            assertEquals(30, second.conductor.orders.limit)
            // What did not help is not tried again.
            if (gains[0] == 0.0) assertEquals(setOf(Shading.FULL), second.play(400).seconds.map { it.third.shading }.toSet())
        }
        assertEquals(Orders(0, Shading.QUARTER), Conductor(emptySet(), least = Shading.QUARTER).orders)
        assertEquals(emptySet<AutoSetting>(), Conductor(emptySet(), least = Shading.QUARTER).learned)
    }

    /** A game with a heavy part returns to its full speed after it, and does not jump back and forth. */
    @Test
    fun letsGoAgain() {
        for (seed in 1L..20) {
            val session = Session(Phone(11.0, seed = seed), Conductor())
            session.play(120)
            session.phone.work = 24.0
            session.play(180)
            assertEquals("$seed", 30, session.conductor.orders.limit)
            session.phone.work = 9.0
            session.play(400)
            assertEquals("$seed", none, session.conductor.orders)
        }
        val restless = (1L..20).map { seed -> Session(Phone(19.0, seed = seed, waves = 0.35), Conductor()).play(3600).changes }
        println("changes of the speed in one hour of a very uneven game: $restless")
        assertTrue("$restless", restless.all { it <= 40 })
    }

    /** From start to start, the size of the picture and what was learned during play come to rest. */
    @Test
    fun settlesFromStartToStart() {
        val options = PlayOptions()
        for (known in listOf(emptySet(), setOf(AutoSetting.HEAVY_GAME))) for (work in 6..60 step 3) {
            var learned = emptySet<AutoSetting>()
            val rows = List(10) { start ->
                val size = options.rowsWith(known + learned)
                val session = Session(Phone(work * (size / 900.0).pow(2), listOf(0.08, 0.14), seed = start + 100L * work), Conductor(learned)).play(300)
                val before = learned.find { it in AutoSetting.learnedPictures }
                val picture = Recovery.pictureAfter(session.speed, options, known, before, session.conductor)
                learned = setOfNotNull(picture) + if (picture == before) session.conductor.learned else emptySet()
                size
            }
            assertTrue("$known $work $rows", rows.drop(5).zipWithNext().count { (a, b) -> a != b } <= 1)
        }
    }

    /** A game that waits for memory gives no answer about shading, and must not run without its limit for minutes. */
    @Test
    fun givesUpATrialThatCannotMeasure() {
        fun end(chip: (Int) -> Int): Pair<Trial.Result, Double> {
            val trial = Trial(Shading.FULL, Shading.HALF)
            return (1..4000).firstNotNullOf { i -> trial.step(0.1, 2, chip(i))?.let { it to i * 0.1 } }
        }
        val (nothing, seconds) = end { 56 }
        assertNull(nothing.helps)
        assertEquals(9.0, seconds, 1.0)
        // A bad moment now and then is not the end.
        assertEquals(false, end { if (it % 75 < 15) 56 else 99 }.first.helps)
    }
}
