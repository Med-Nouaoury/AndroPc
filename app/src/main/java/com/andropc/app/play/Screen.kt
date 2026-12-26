package com.andropc.app.play

import android.view.Surface

/** The screen of the Windows side: its pictures come in here and touches go back. */
object Screen {
    init {
        System.loadLibrary("andropc")
    }

    enum class Button { LEFT, RIGHT, MIDDLE }

    /** Windows' code for a key, and the key's place on the keyboard, which many games read instead. */
    enum class Key(val code: Int, val scan: Int) {
        W(0x57, 0x11),
        A(0x41, 0x1E),
        S(0x53, 0x1F),
        D(0x44, 0x20),
        E(0x45, 0x12),
        F(0x46, 0x21),
        ENTER(0x0D, 0x1C),
        ESCAPE(0x1B, 0x01),
        SPACE(0x20, 0x39),
        SHIFT(0xA0, 0x2A),
    }

    /** Waits for Windows programs at the socket [path] from now on. False if Android refuses. */
    external fun listen(path: String): Boolean

    /** Where to show pictures, or null while the app has no window. */
    external fun setSurface(surface: Surface?, width: Int, height: Int)

    /** How many pictures Windows programs have shown since the app started. */
    external fun frames(): Int

    fun moveBy(x: Int, y: Int) = input(0, x, y, 0)

    fun press(button: Button, down: Boolean) = input(2, button.ordinal, if (down) 1 else 0, 0)

    fun press(key: Key, down: Boolean) = input(3, key.code, key.scan, if (down) 1 else 0)

    /** See InputKind in screen_protocol.h. */
    private external fun input(kind: Int, b: Int, c: Int, d: Int)
}
