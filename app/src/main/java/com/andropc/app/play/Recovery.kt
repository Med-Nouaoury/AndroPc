package com.andropc.app.play

import android.content.Context
import com.andropc.app.plan.Problem

/** What the app does differently in one start of a game. [libraries] should come from installers in the game's folder. */
data class Attempt(val auto: Set<AutoSetting> = emptySet(), val libraries: Set<String> = emptySet())

/**
 * Finds the next way to start a game that ended before the player could play it. Each step is slower or looks worse than
 * the usual way, so none is tried without a reason, and none twice.
 */
object Recovery {
    /** A game that has shown pictures for this long works. If it ends then, the player or the game wanted that. */
    const val WORKS_SECONDS = 20

    /** Null when nothing is left. [canInstall] tells whether the game's folder has an installer for one of the libraries. */
    fun next(problem: Problem?, last: Attempt, options: PlayOptions, canInstall: (Set<String>) -> Boolean): Attempt? = when (problem) {
        is Problem.MissingLibraries -> {
            val new = problem.names - last.libraries
            if (new.isNotEmpty() && canInstall(new)) last.copy(libraries = last.libraries + new) else null
        }
        // DirectX 12 has no second layer.
        is Problem.NoGraphics -> if (problem.directX12) null else last.with(AutoSetting.OTHER_LAYER, options)
        is Problem.Crash -> last.with(AutoSetting.CAREFUL, options)
        is Problem.MissingFunction, null -> null
    }

    /**
     * The learned step for the next start, see [PlayOptions.stepsWith], judged by a session with [options], [known] about the
     * game and phone, and [learned] before. The first minute of a game is not enough: it loads, and a menu says nothing about
     * the game itself.
     *
     * A good average is not enough either. Down to the smallest picture the app goes for a fluent game. The steps after that
     * cost more of its looks, so they are only for one that the graphics chip does not keep at [PlayOptions.STEADY].
     */
    fun pictureAfter(speed: SessionSpeed, options: PlayOptions, known: Set<AutoSetting>, learned: AutoSetting?): AutoSetting? {
        val pictures = speed.average ?: return learned
        val busy = speed.chipBusy ?: return learned
        if (speed.seconds < MEASURED_SECONDS) return learned
        val auto = known + setOfNotNull(learned)
        val now = options.stepsWith(auto)
        // More than 60 is a wish, not a reason for a worse picture.
        val goal = minOf(options.limitWith(auto), 60)
        val unsteady = speed.chipTooSlow!! > 0.1
        val smallest = PlayOptions.SMALLEST
        val chosen = options.rows > 0
        val next = when {
            now >= smallest || chosen -> when {
                unsteady && options.steady -> maxOf(now, smallest) + 1
                // A chosen size has nothing between the first of these steps and none.
                hasTimeLeft(speed, goal) -> if (chosen && now <= smallest + 1) 0 else now - 1
                else -> now
            }
            busy >= MOSTLY && pictures < goal * 0.5 -> smallest
            unsteady || (busy >= MOSTLY && pictures < goal * 0.75) -> now + 1
            hasTimeLeft(speed, goal) -> now - 1
            else -> now
        }.coerceIn(0, smallest + 2)
        if (next == now) return learned
        val step = if (next > smallest || chosen) next else next - AutoSetting.knownSteps(known)
        return AutoSetting.learnedPictures.find { it.steps == step }
    }

    /** The next size has half as many pixels again, which still leaves the chip some time. */
    private fun hasTimeLeft(speed: SessionSpeed, goal: Int) =
        speed.chipLoad!! < 50 && speed.average!! >= goal * 0.9 && speed.chipTooSlow!! < 0.02

    private const val MEASURED_SECONDS = 90

    /** Not all of the time, because a game loads in between. */
    private const val MOSTLY = 0.65

    private fun Attempt.with(setting: AutoSetting, options: PlayOptions) =
        if (setting in auto || !setting.worksWith(options)) null else copy(auto = auto + setting)
}

/** Remembers which settings a game turned out to need. */
class LearnedStore(context: Context) {
    private val store = context.getSharedPreferences("learned", Context.MODE_PRIVATE)

    /** An update may have removed the reason, so what was learned before it does not count. */
    private val version = context.packageManager.getPackageInfo(context.packageName, 0).longVersionCode.toString()

    fun of(gameId: String): Set<AutoSetting> {
        val words = store.getString(gameId, null)?.split(' ') ?: return emptySet()
        if (words.first() != version) return emptySet()
        return words.drop(1).mapNotNullTo(mutableSetOf()) { word -> AutoSetting.entries.find { it.name == word } }
    }

    fun save(gameId: String, settings: Set<AutoSetting>) {
        if (settings.isEmpty()) forget(gameId) else store.edit().putString(gameId, (listOf(version) + settings.map { it.name }).joinToString(" ")).apply()
    }

    fun forget(gameId: String) = store.edit().remove(gameId).apply()
}
