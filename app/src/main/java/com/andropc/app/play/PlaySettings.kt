package com.andropc.app.play

import android.content.Context
import android.hardware.display.DisplayManager
import android.view.Display
import androidx.annotation.StringRes
import com.andropc.app.R
import com.andropc.app.engine.ScreenMode
import kotlin.math.roundToInt

/** How many rows of pixels games draw. Android stretches the picture over the whole screen. */
enum class Sharpness(val rows: Int, @StringRes val label: Int) {
    FAST(720, R.string.sharpness_fast),
    BALANCED(900, R.string.sharpness_balanced),
    SHARP(1080, R.string.sharpness_sharp),
}

/** What the player chose for all games. */
class PlaySettings(private val context: Context) {
    private val store = context.getSharedPreferences("play", Context.MODE_PRIVATE)

    var sharpness: Sharpness
        get() = Sharpness.entries.find { it.name == store.getString("sharpness", null) } ?: Sharpness.BALANCED
        set(value) = store.edit().putString("sharpness", value.name).apply()

    /** The most pictures per second. */
    var speedLimit: Int
        get() = store.getInt("speedLimit", USUAL_SPEED_LIMIT)
        set(value) = store.edit().putInt("speedLimit", value).apply()

    /** Whether the keyboard is on the screen instead of the controller. */
    var keyboard: Boolean
        get() = store.getBoolean("keyboard", false)
        set(value) = store.edit().putBoolean("keyboard", value).apply()

    /** The Windows screen that fills this phone's screen. */
    fun screenMode(): ScreenMode {
        val display = context.getSystemService(DisplayManager::class.java).getDisplay(Display.DEFAULT_DISPLAY)
        // Not the size in use: some phones draw fewer pixels to save power, which does not change the shape.
        val mode = display.supportedModes.maxBy { it.physicalWidth * it.physicalHeight }
        val hertz = display.supportedModes.maxOf { it.refreshRate }.roundToInt()
        val long = maxOf(mode.physicalWidth, mode.physicalHeight)
        val short = minOf(mode.physicalWidth, mode.physicalHeight)
        return ScreenMode.shapedLike(long, short, sharpness.rows, hertz)
    }

    companion object {
        val SPEED_LIMITS = listOf(30, 60, 120)

        /** A light scene that ran faster would only heat the phone, and the next heavy one would be slower. */
        private const val USUAL_SPEED_LIMIT = 60
    }
}
