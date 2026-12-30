package com.andropc.app.play

import com.andropc.app.play.PlayOptions.Companion.GOOD
import com.andropc.app.play.PlayOptions.Companion.STEADY
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.sqrt

/**
 * Keeps a running game at an even speed when the graphics chip cannot keep up its full one: at [GOOD] real pictures per
 * second, or at [STEADY] if that is too much.
 *
 * Holding a game back costs no detail, and lets the chip rest in light scenes, so that it is cooler and faster in the heavy
 * ones. If [STEADY] is still too much, it tries lighter shading. How much that saves differs between games and chips, and it
 * may save nothing. So it is not assumed but tried, see [Trial], and only kept when it helps.
 *
 * [learned] is what earlier sessions found out, and [least] the shading that the player chose.
 */
class Conductor(learned: Set<AutoSetting> = emptySet(), private val least: Shading = Shading.FULL, private val say: (String) -> Unit = {}) {
    /** Pictures per second that the game is held at now: 0 for none, [GOOD] or [STEADY]. Stays the same during a trial, unlike the limit in [orders]. */
    var hold = if (AutoSetting.STEADY in learned) STEADY else 0
        private set
    private var shading = maxOf(
        least,
        when {
            AutoSetting.LIGHTEST in learned -> Shading.QUARTER
            AutoSetting.LIGHTER in learned -> Shading.HALF
            else -> Shading.FULL
        },
    )

    /** What has helped in a trial, and whether the step after it did not. */
    private var proven = shading
    private var useless = AutoSetting.FULL_SHADING in learned
    private var trial: Trial? = null

    /** The last seconds with pictures, up to [WINDOW]. */
    private val recent = ArrayDeque<Second>()
    private var seconds = 0.0
    private var pictures = 0
    private var chipTime = 0.0
    private var workTime = 0.0

    /** How much of [seconds] the phone told how busy the chip was. */
    private var known = 0.0

    /** The clock in MHz that the chip can keep up while it has no pause: from the last such second, or the fastest so far. */
    private var fullClock = 0
    private var hadNoPause = false
    private var calm = 0
    private var patience = FIRST_PATIENCE
    private var relaxed = false
    private var sinceChange = 0
    private var missedSinceChange = 0

    val orders get() = Orders(if (trial == null) hold else 0, trial?.shading ?: shading)

    /** Whether the game would be drawn otherwise without the conductor. */
    val eased get() = hold > 0 || shading > least

    /** Whether everything that was done did not keep the game at the speed it is held at. */
    val stillSlow get() = sinceChange >= WINDOW && missedSinceChange > sinceChange * 0.1

    /** For the next start of the game. */
    val learned: Set<AutoSetting>
        get() = buildSet {
            if (hold == STEADY) add(AutoSetting.STEADY)
            if (shading > least) add(if (shading == Shading.HALF) AutoSetting.LIGHTER else AutoSetting.LIGHTEST)
            if (useless) add(AutoSetting.FULL_SHADING)
        }

    /**
     * Called several times in a second, with the time since the last call in [elapsed], the [shown] pictures of the game in it, and
     * how busy the graphics chip was in percent and its [clock] in MHz, or null when the phone does not tell. A game that is too
     * slow then counts as one that waits for its chip, as heavy games do. Whether there is time left can only be tried.
     */
    fun step(elapsed: Double, shown: Int, chip: Int?, canShade: Boolean, clock: Int? = null): Orders {
        trial?.let { now ->
            when (val result = now.step(elapsed, shown, chip)) {
                null -> return orders
                else -> finish(now, result)
            }
        }
        seconds += elapsed
        pictures += shown
        chipTime += elapsed * (chip ?: 100)
        workTime += elapsed * workOf(chip ?: 100, clock)
        if (chip != null) known += elapsed
        if (seconds >= 1) {
            if (pictures > 0) judge((pictures / seconds + 0.5).toInt(), chipTime / seconds, (workTime / seconds).takeIf { known >= seconds / 2 }, canShade)
            seconds = 0.0
            known = 0.0
            pictures = 0
            chipTime = 0.0
            workTime = 0.0
        }
        return orders
    }

    /**
     * How much of what the chip can do the game takes, in percent. A chip with little to do goes slower and then looks almost as
     * busy as before, which would hide that there is time left.
     */
    private fun workOf(busy: Int, clock: Int?): Double {
        if (clock == null || clock <= 0) return busy.toDouble()
        if (busy >= NO_PAUSE) {
            fullClock = clock
            hadNoPause = true
        } else if (!hadNoPause) fullClock = maxOf(fullClock, clock)
        return if (fullClock == 0) busy.toDouble() else busy * minOf(1.0, clock.toDouble() / fullClock)
    }

    /** [work] as in [workOf], or null when nothing is known about it. */
    private fun judge(speed: Int, busy: Double, work: Double?, canShade: Boolean) {
        fun below(goal: Int) = busy >= SessionSpeed.BUSY && speed < goal - SessionSpeed.UNEVEN
        // Held at GOOD, a game that comes close to it is better off than at STEADY.
        val slow = below(if (hold == 0) GOOD else STEADY)
        recent.addLast(Second(speed, slow))
        sinceChange++
        if (below(if (hold == STEADY) STEADY else GOOD)) missedSinceChange++
        if (recent.size >= ENOUGH && recent.count { it.slow } >= recent.size / 4.0) return worsen(recent.map { it.speed }.average(), canShade)
        if (recent.size == WINDOW) recent.removeFirst()
        val calmAt = if (shading > least) CALM else if (hold == STEADY) CALM_FOR_GOOD else CALM_FOR_ALL
        // Without knowing, a game that keeps the speed it is held at gets the next one for a try. If that is too much, [patience]
        // makes the time until the next try longer and longer.
        val timeLeft = if (work == null) hold == 0 || speed >= hold - SessionSpeed.UNEVEN else work < calmAt
        calm = if (slow) 0 else if (timeLeft) calm + 1 else maxOf(calm - 1, 0)
        if (calm >= patience && eased) relax()
    }

    /** The game is too slow. */
    private fun worsen(speed: Double, canShade: Boolean) {
        if (relaxed) patience = minOf(patience * 2, MOST_PATIENCE)
        relaxed = false
        val next = Shading.entries.getOrNull(shading.ordinal + 1)
        // Holding a game back is not enough for one that is always slower.
        val needsMore = hold == STEADY || speed < STEADY
        val before = hold
        hold = if (needsMore || hold == GOOD) STEADY else GOOD
        val changed = hold != before
        if (changed) say("held at $hold pictures per second")
        if (needsMore && next != null) {
            if (next <= proven) {
                shading = next
                say("shading ${next.pixels} again")
                return forget(changed = true)
            } else if (canShade && !useless) {
                trial = Trial(shading, next)
                say("trying shading ${next.pixels}")
            }
        }
        // With nothing left to do, the time since the last change goes on, for [stillSlow].
        forget(changed)
    }

    /** The chip has had much time left for a while. */
    private fun relax() {
        if (shading > least) shading = Shading.entries[shading.ordinal - 1] else hold = if (hold == STEADY) GOOD else 0
        say("time left, so back to $orders")
        relaxed = true
        forget(changed = true)
    }

    private fun finish(trial: Trial, result: Trial.Result) {
        this.trial = null
        say("shading ${trial.to.pixels}: $result")
        when (result.helps) {
            true -> {
                shading = trial.to
                proven = trial.to
            }
            false -> useless = true
            null -> Unit  // the scene did not allow it, so another time
        }
        forget(changed = true)
    }

    private fun forget(changed: Boolean) {
        recent.clear()
        calm = 0
        if (changed) {
            sinceChange = 0
            missedSinceChange = 0
        }
    }

    /** [slow]: because of the graphics chip. */
    private class Second(val speed: Int, val slow: Boolean)

    private companion object {
        /** In seconds. */
        const val WINDOW = 20
        const val ENOUGH = 10
        const val FIRST_PATIENCE = 45
        const val MOST_PATIENCE = 720

        /** The chip does not get more to do than it can, from here on. In percent. */
        const val NO_PAUSE = 95

        /**
         * How much of what the chip can do a held game may take, in percent, before it is held less: with lighter shading, at
         * [STEADY], and at [GOOD]. The faster speed then takes at most nine tenths.
         */
        const val CALM = 45.0
        const val CALM_FOR_GOOD = 67.0
        const val CALM_FOR_ALL = 60.0
    }
}

/**
 * Finds out during play how much time for a picture the shading [to] saves, compared with [from].
 *
 * What a picture costs changes all the time with the scene and the heat, by more than the difference that is looked for. So
 * both take turns every one and a half seconds, in the order from, to, to, from. A slow change of the scene then falls on both
 * alike, and each such round gives one independent estimate. The trial ends as soon as they agree well enough. On recorded
 * play of GTA IV and God of War this found a gain of 8% in more than nine of ten cases within half a minute, and mistook
 * nothing for a gain in 7% of the cases or fewer.
 */
class Trial(val from: Shading, val to: Shading) {
    /** [helps] is null when it could not be found out. */
    data class Result(val helps: Boolean?, val gain: Double, val rounds: Int) {
        override fun toString() = when (helps) {
            null -> "not found out"
            else -> "%.0f%% less time for a picture after %d rounds, %s".format(java.util.Locale.ROOT, gain * 100, rounds, if (helps) "kept" else "not kept")
        }
    }

    private val times = DoubleArray(4)
    private val savings = mutableListOf<Double>()
    private var turn = 0
    private var time = 0.0
    private var measured = 0.0
    private var pictures = 0
    private var chipTime = 0.0
    private var spent = 0.0

    /** How many turns in a row said nothing, because the game waited for something else than the chip, mostly for memory. */
    private var wasted = 0

    val shading get() = if (turn == 1 || turn == 2) to else from

    fun step(elapsed: Double, shown: Int, chip: Int?): Result? {
        spent += elapsed
        time += elapsed
        // Pictures that were begun with the other shading are still on their way.
        if (time > SETTLE + elapsed / 2) {
            measured += elapsed
            pictures += shown
            chipTime += elapsed * (chip ?: 100)
        }
        if (time < SETTLE + MEASURE) return null
        // Only while the chip is what the game waits for does the time for a picture say something about its work.
        val valid = pictures >= 5 && chipTime / measured >= SessionSpeed.BUSY
        if (valid) times[turn] = measured / pictures
        wasted = if (valid) 0 else wasted + 1
        turn = if (valid) turn + 1 else 0
        time = 0.0
        measured = 0.0
        pictures = 0
        chipTime = 0.0
        if (turn == 4) {
            turn = 0
            savings += ln(times[1] * times[2] / (times[0] * times[3])) / 2
            decide()?.let { return it }
        }
        return if (spent > LONGEST || wasted == MOST_WASTED) Result(null, 0.0, savings.size) else null
    }

    private fun decide(): Result? {
        val n = savings.size
        if (n < FEWEST_ROUNDS) return null
        val mean = savings.average()
        val unsure = CERTAIN[n - FEWEST_ROUNDS] * sqrt(savings.sumOf { (it - mean) * (it - mean) } / (n - 1) / n)
        val gain = 1 - exp(mean)
        val low = 1 - exp(mean + unsure)
        val high = 1 - exp(mean - unsure)
        return when {
            gain >= WANTED && low > WANTED - 0.015 -> Result(true, gain, n)
            high < WANTED -> Result(false, gain, n)
            n == FEWEST_ROUNDS + CERTAIN.lastIndex -> Result(gain >= WANTED && low > 0, gain, n)
            else -> null
        }
    }

    private companion object {
        /** In seconds. */
        const val SETTLE = 0.5
        const val MEASURE = 1.0
        const val LONGEST = 150.0

        /** The game is not held back during a trial, so one that cannot find anything out only heats the phone. */
        const val MOST_WASTED = 6
        const val FEWEST_ROUNDS = 4

        /** Less than this is not worth a coarser picture. */
        const val WANTED = 0.04

        /** For [FEWEST_ROUNDS] and more: how many standard errors leave one chance in ten on one side (Student's t). */
        val CERTAIN = doubleArrayOf(1.64, 1.53, 1.48, 1.44, 1.41, 1.40, 1.38)
    }
}
