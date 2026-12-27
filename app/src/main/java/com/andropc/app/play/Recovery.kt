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
     * Whether a session shows that the graphics chip cannot draw so many pixels. The first minutes of a game are not enough:
     * then it prepares shaders and loads, and a menu says nothing about the game itself.
     */
    fun needsFewerPixels(speed: SessionSpeed, options: PlayOptions): Boolean {
        val pictures = speed.average ?: return false
        val busy = speed.chipBusy ?: return false
        return AutoSetting.FEWER_PIXELS.worksWith(options) && speed.seconds >= MEASURED_SECONDS && busy >= MOSTLY && pictures < options.speedLimit * 0.75
    }

    private const val MEASURED_SECONDS = 180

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
