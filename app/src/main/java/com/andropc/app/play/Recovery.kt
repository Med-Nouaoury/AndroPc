package com.andropc.app.play

import android.content.Context
import com.andropc.app.plan.Problem

/**
 * What the app does differently in one start of a game. [libraries] should come from installers in the game's folder.
 * [repeated]: a crash has already been answered by starting the game once more in the same way. [explains]: Wine writes down
 * what the game asks about cards and screens, see [com.andropc.app.engine.Windows.play].
 */
data class Attempt(val auto: Set<AutoSetting> = emptySet(), val libraries: Set<String> = emptySet(), val repeated: Boolean = false, val explains: Boolean = false)

/**
 * Finds the next way to start a game that ended before the player could play it. Each step is slower or looks worse than
 * the usual way, so none is tried without a reason, and none twice. Only a crash is first answered with the same way again.
 */
object Recovery {
    /** A game that has shown pictures for this long works. If it ends then, the player or the game wanted that. */
    const val WORKS_SECONDS = 20

    /** Null when nothing is left. [is64Bit]: what crashed was a 64-bit program, for which there are two translators. [otherDriver] is the graphics driver to try after that of [last], see [com.andropc.app.engine.Windows.otherDriver]. [known] is what the app has set for the game anyway. [canInstall] tells whether the game's folder has an installer for one of the libraries. */
    fun next(problem: Problem?, last: Attempt, options: PlayOptions, is64Bit: Boolean, otherDriver: AutoSetting?, known: Set<AutoSetting> = emptySet(), canInstall: (Set<String>) -> Boolean): Attempt? = when (problem) {
        is Problem.MissingLibraries -> {
            val new = problem.names - last.libraries
            if (new.isNotEmpty() && canInstall(new)) last.copy(libraries = last.libraries + new) else null
        }
        // DirectX 12 has no second layer.
        is Problem.NoGraphics -> if (problem.directX12) null else last.with(AutoSetting.OTHER_LAYER, options)
        // Some games crash at one start in five or so, when two of their threads come in an order that is rare on a PC. The
        // slower ways would seem to help then, and the game would keep them for nothing.
        is Problem.Crash -> if (!last.repeated) last.copy(repeated = true) else
            otherDriver?.let { last.with(it, options) } ?: last.with(AutoSetting.CAREFUL, options) ?: if (is64Bit) last.with(AutoSetting.OTHER_TRANSLATOR, options) else null
        // A game does not say what it missed. First a screen as every PC has one, and then instead a card that was made for PCs:
        // a larger picture that did not help would only make the game slower.
        Problem.Refused -> if (AutoSetting.PC_CARD in last.auto) null else {
            val screen = last.with(AutoSetting.PC_SCREEN, options)?.takeIf { options.rowsWith(known + it.auto) > options.rowsWith(known + last.auto) }
            (screen ?: last.copy(auto = last.auto - AutoSetting.PC_SCREEN).with(AutoSetting.PC_CARD, options))?.copy(explains = true)
        }
        is Problem.MissingFunction, null -> null
    }

    /**
     * Whether a window about graphics was the reason for the end. A game that does not accept the card says so soon and before
     * its first picture. One that was played for [pictures] seconds, or in ordinary windows, had only mentioned it.
     */
    fun believes(problem: Problem?, pictures: Int, seconds: Long) = problem != Problem.Refused || (pictures < SEEN_SECONDS && seconds < REFUSES_SECONDS)

    /**
     * The learned size of the picture for the next start, judged by a session with [options], [known] about the game and phone,
     * and [learned] before. The first minute of a game is not enough: it loads, and a menu says nothing about the game itself.
     *
     * A game that [conductor] keeps at [PlayOptions.STEADY] stays as it is. Only one that it could not keep there gets a
     * smaller picture. All others are to be as fluent as they can, up to 60.
     */
    fun pictureAfter(speed: SessionSpeed, options: PlayOptions, known: Set<AutoSetting>, learned: AutoSetting?, conductor: Conductor): AutoSetting? {
        val pictures = speed.average ?: return learned
        val busy = speed.chipBusy ?: return learned
        if (options.rows > 0 || speed.seconds < MEASURED_SECONDS) return learned
        // More than 60 is a wish, not a reason for a worse picture.
        val goal = minOf(options.speedLimit, 60)
        val change = when {
            conductor.eased -> if (conductor.stillSlow) 1 else return learned
            busy >= MOSTLY && pictures < goal * 0.5 -> 2
            busy >= MOSTLY && pictures < goal * 0.75 -> 1
            // The next size has half as many pixels again, which still leaves the chip some time.
            speed.chipLoad!! < 50 && pictures >= goal * 0.9 -> -1
            else -> return learned
        }
        val sizes = if (AutoSetting.PC_SCREEN in known) 0..PlayOptions.AUTOMATIC_ROWS.indexOf(PlayOptions.PC_ROWS) else PlayOptions.AUTOMATIC_ROWS.indices
        val before = known.sumOf { it.steps }
        val now = (before + (learned?.steps ?: 0)).coerceIn(sizes)
        val next = (now + change).coerceIn(sizes)
        return if (next == now) learned else AutoSetting.learnedPictures.find { it.steps == next - before }
    }

    /**
     * What a game needs from now on, after Android closed it during play because memory ran out. Android can move most of a
     * game out of memory for a while, but nothing that the graphics chip uses, and textures are the largest part of that.
     * [ways] are those of [AutoSetting.savingMemory].
     */
    fun afterClosing(learned: Set<AutoSetting>, ways: List<Pair<AutoSetting, AutoSetting>>): Set<AutoSetting> = ways.fold(learned) { now, (first, second) ->
        if (first in now || second in now) now - first + second else now + first
    }

    private const val MEASURED_SECONDS = 90

    /** The window with the refusal can itself count as a picture for a moment. */
    private const val SEEN_SECONDS = 3

    /** With the time that a player needs to read the window. */
    private const val REFUSES_SECONDS = 300

    /** Not all of the time, because a game loads in between. */
    private const val MOSTLY = 0.65

    private fun Attempt.with(setting: AutoSetting, options: PlayOptions) =
        if (setting in auto || !setting.worksWith(options)) null else copy(auto = auto + setting)
}

/** Remembers which settings a game turned out to need. */
class LearnedStore(context: Context) {
    private val store = context.getSharedPreferences("learned", Context.MODE_PRIVATE)

    private val version = context.packageManager.getPackageInfo(context.packageName, 0).longVersionCode.toString()

    fun of(gameId: String): Set<AutoSetting> = store.getString(gameId, null)?.let { read(it, version) }.orEmpty()

    /**
     * What the next start of a game does. Two crashes in a row can be chance, and the ways that then helped are slower or need
     * more memory. So the start after them tries the usual way once more, and only what helps a second time is kept.
     */
    fun forStart(gameId: String): Set<AutoSetting> {
        val all = of(gameId)
        val start = firstTry(all, sure = store.getString("$gameId sure", null) == version)
        if (start != all) sure(gameId)
        return start
    }

    /** From now on, what helps this game after crashes is kept, until the next update of the app. */
    fun sure(gameId: String) = store.edit().putString("$gameId sure", version).apply()

    fun save(gameId: String, settings: Set<AutoSetting>) {
        if (settings.isEmpty()) forget(gameId) else store.edit().putString(gameId, (listOf(version) + settings.map { it.name }).joinToString(" ")).apply()
    }

    fun forget(gameId: String) = store.edit().remove(gameId).apply()

    /** Android closed the game at this [time] because memory ran out. Each time counts once, however often the app asks. */
    fun closed(gameId: String, time: Long, ways: List<Pair<AutoSetting, AutoSetting>>) {
        val key = "$gameId closed"
        if (time <= store.getLong(key, 0)) return
        store.edit().putLong(key, time).apply()
        save(gameId, Recovery.afterClosing(of(gameId), ways))
    }

    companion object {
        fun firstTry(learned: Set<AutoSetting>, sure: Boolean) = if (sure) learned else learned - AutoSetting.afterCrashes

        /**
         * What [text] says for this [version] of the app. An update may have removed the reason for the rest, so only
         * [AutoSetting.lasting] outlives one. Without it, every heavy game would first heat the phone up again.
         */
        fun read(text: String, version: String): Set<AutoSetting> {
            val words = text.split(' ')
            val learned = words.drop(1).mapNotNull { word -> AutoSetting.entries.find { it.name == word } }.toSet()
            return if (words.first() == version) learned else learned intersect AutoSetting.lasting
        }
    }
}
