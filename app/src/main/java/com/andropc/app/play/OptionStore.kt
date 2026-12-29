package com.andropc.app.play

import android.content.Context
import android.hardware.display.DisplayManager
import android.view.Display
import com.andropc.app.engine.ScreenMode
import kotlin.math.roundToInt

/** Keeps the options for all games, and those of games that have their own. */
class OptionStore(context: Context) {
    private val store = context.getSharedPreferences("options", Context.MODE_PRIVATE)

    val general get() = read(GENERAL) ?: PlayOptions()

    /** Null while the game follows [general]. */
    fun own(gameId: String): PlayOptions? = read(gameId)

    /** Its own, or [general] with what the app sets by itself for the game's engine. */
    fun forGame(gameId: String?, auto: Set<AutoSetting>) = gameId?.let(::own) ?: general.suitedTo(auto)

    /**
     * Changes the options that the game uses: its own if it has some, otherwise those for all games. When the app has
     * changed those for this game, they get to be its own, because they would not suit the others.
     */
    fun saveFor(gameId: String?, options: PlayOptions, auto: Set<AutoSetting>) {
        val all = general
        save(gameId?.takeIf { store.contains(it) || all.suitedTo(auto) != all }, options)
    }

    /** With no [gameId] for all games. */
    fun save(gameId: String?, options: PlayOptions) = store.edit().putString(gameId ?: GENERAL, options.toJson()).apply()

    /** The game follows [general] from now on. */
    fun forget(gameId: String) = store.edit().remove(gameId).apply()

    private fun read(key: String) = store.getString(key, null)?.let(PlayOptions::fromJson)

    private companion object {
        /** Not a game: those have UUIDs. */
        const val GENERAL = "general"
    }
}

private val Context.mainDisplay get() = getSystemService(DisplayManager::class.java).getDisplay(Display.DEFAULT_DISPLAY)

private val Display.fastest get() = supportedModes.maxOf { it.refreshRate }.roundToInt()

/** What [Screen.smoothen] needs to know on this phone. */
fun PlayOptions.smoothHertz(context: Context, hold: Int) = if (smooth && !unevenWithMore(hold)) minOf(screenHertz(hold), context.mainDisplay.fastest) else 0

/** The Windows screen that these options give on this phone. */
fun PlayOptions.screenMode(context: Context, auto: Set<AutoSetting> = emptySet()): ScreenMode {
    val display = context.mainDisplay
    // Not the size in use: some phones draw fewer pixels to save power, which does not change the shape.
    val mode = display.supportedModes.maxBy { it.physicalWidth * it.physicalHeight }
    val hertz = display.fastest
    return screenMode(maxOf(mode.physicalWidth, mode.physicalHeight), minOf(mode.physicalWidth, mode.physicalHeight), hertz, auto)
}
