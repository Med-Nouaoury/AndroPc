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

    fun forGame(gameId: String?) = gameId?.let(::own) ?: general

    /** Changes the options that the game uses: its own if it has some, otherwise those for all games. */
    fun saveFor(gameId: String?, options: PlayOptions) = save(gameId?.takeIf(store::contains), options)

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

/** The Windows screen that these options give on this phone. */
fun PlayOptions.screenMode(context: Context): ScreenMode {
    val display = context.getSystemService(DisplayManager::class.java).getDisplay(Display.DEFAULT_DISPLAY)
    // Not the size in use: some phones draw fewer pixels to save power, which does not change the shape.
    val mode = display.supportedModes.maxBy { it.physicalWidth * it.physicalHeight }
    val hertz = display.supportedModes.maxOf { it.refreshRate }.roundToInt()
    return screenMode(maxOf(mode.physicalWidth, mode.physicalHeight), minOf(mode.physicalWidth, mode.physicalHeight), hertz)
}
