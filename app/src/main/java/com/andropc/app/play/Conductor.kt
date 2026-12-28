package com.andropc.app.play

import com.andropc.app.play.PlayOptions.Companion.STEADY
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.sqrt

/**
 * Keeps a running game at [STEADY] real pictures per second or more, when the graphics chip lets it fall below that.
 *
 * First it holds the game at [STEADY]. That costs no detail, and lets the chip rest in light scenes, so that it is cooler and
 * faster in the heavy ones. If that is not enough, it tries lighter shading. How much that saves differs between games and
 * chips, and it may save nothing. So it is not assumed but tried, see [Trial], and only kept when it helps.
 *
 * [learned] is what earlier sessions found out, and [least] the shading that the player chose.
 */
class Conductor(learned: Set<AutoSetting> = emptySet(), private val least: Shading = Shading.FULL, private val say: (String) -> Unit = {}) {
    private var held = AutoSetting.STEADY in learned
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
    private var calm = 0
    private var patience = FIRST_PATIENCE
    private var relaxed = false
    private var sinceChange = 0
    private var slowSinceChange = 0

    val orders get() = Orders(if (held && trial == null) STEADY else 0, trial?.shading ?: shading)

    /** Stays the same during a trial, unlike the limit in [orders]. */
    val holds get() = held

    /** Whether the game would be drawn otherwise without the conductor. */
    val eased get() = held || shading > least

    /** Whether everything that was done did not keep the game at [STEADY]. */
    val stillSlow get() = sinceChange >= WINDOW && slowSinceChange > sinceChange * 0.1

    /** For the next start of the game. */
    val learned: Set<AutoSetting>
        get() = buildSet {
            if (held) add(AutoSetting.STEADY)
            if (shading > least) add(if (shading == Shading.HALF) AutoSetting.LIGHTER else AutoSetting.LIGHTEST)
            if (useless) add(AutoSetting.FULL_SHADING)
        }

    /**
     * Called several times in a second, with the time since the last call in [elapsed], the [shown] pictures of the game in it, and
     * how busy the graphics chip is in percent, or null when the phone does not tell.
     */
    fun step(elapsed: Double, shown: Int, chip: Int?, canShade: Boolean): Orders {
        trial?.let { now ->
            when (val result = now.step(elapsed, shown, chip)) {
                null -> return orders
                else -> finish(now, result)
            }
        }
        seconds += elapsed
        pictures += shown
        chipTime += elapsed * (chip ?: 100)
        if (seconds >= 1) {
            if (pictures > 0) judge((pictures / seconds + 0.5).toInt(), chipTime / seconds, canShade)
            seconds = 0.0
            pictures = 0
            chipTime = 0.0
        }
        return orders
    }

    private fun judge(speed: Int, busy: Double, canShade: Boolean) {
        val slow = busy >= SessionSpeed.BUSY && speed < SessionSpeed.ALMOST_STEADY
        recent.addLast(Second(speed, slow))
        sinceChange++
        if (slow) slowSinceChange++
        if (recent.size >= ENOUGH && recent.count { it.slow } >= recent.size / 4.0) return worsen(recent.map { it.speed }.average(), canShade)
        if (recent.size == WINDOW) recent.removeFirst()
        calm = if (slow) 0 else if (busy < CALM) calm + 1 else maxOf(calm - 1, 0)
        if (calm >= patience && (held || shading > least)) relax()
    }

    /** The game is too slow. */
    private fun worsen(speed: Double, canShade: Boolean) {
        if (relaxed) patience = minOf(patience * 2, MOST_PATIENCE)
        relaxed = false
        val next = Shading.entries.getOrNull(shading.ordinal + 1)
        // Holding a game back is not enough for one that is always slower.
        val needsMore = held || speed < STEADY
        if (!held) say("held at $STEADY pictures per second")
        val changed = !held
        held = true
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
        if (shading > least) shading = Shading.entries[shading.ordinal - 1] else held = false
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
            slowSinceChange = 0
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

        /** Held at [STEADY] with the chip busy for less of the time than this, a game could nearly run at twice the speed. */
        const val CALM = 45.0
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
        return if (spent > LONGEST) Result(null, 0.0, savings.size) else null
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
        const val FEWEST_ROUNDS = 4

        /** Less than this is not worth a coarser picture. */
        const val WANTED = 0.04

        /** For [FEWEST_ROUNDS] and more: how many standard errors leave one chance in ten on one side (Student's t). */
        val CERTAIN = doubleArrayOf(1.64, 1.53, 1.48, 1.44, 1.41, 1.40, 1.38)
    }
}
