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
        W(0x57, 0x11), A(0x41, 0x1E), S(0x53, 0x1F), D(0x44, 0x20),
        Q(0x51, 0x10), E(0x45, 0x12), R(0x52, 0x13), T(0x54, 0x14), P(0x50, 0x19),
        F(0x46, 0x21), G(0x47, 0x22), H(0x48, 0x23),
        Z(0x5A, 0x2C), X(0x58, 0x2D), C(0x43, 0x2E), V(0x56, 0x2F), B(0x42, 0x30), N(0x4E, 0x31),
        N1(0x31, 0x02), N2(0x32, 0x03), N3(0x33, 0x04), N4(0x34, 0x05), N5(0x35, 0x06),
        N6(0x36, 0x07), N7(0x37, 0x08), N8(0x38, 0x09), N9(0x39, 0x0A), N0(0x30, 0x0B),
        ENTER(0x0D, 0x1C), ESCAPE(0x1B, 0x01), BACKSPACE(0x08, 0x0E), TAB(0x09, 0x0F),
        SPACE(0x20, 0x39), SHIFT(0xA0, 0x2A), CONTROL(0xA2, 0x1D), CAPS_LOCK(0x14, 0x3A),
        // The arrows share their place with the number pad, and 0x100 tells them apart.
        UP(0x26, 0x148), DOWN(0x28, 0x150), LEFT(0x25, 0x14B), RIGHT(0x27, 0x14D),
        NUM8(0x68, 0x48), NUM2(0x62, 0x50), NUM4(0x64, 0x4B), NUM6(0x66, 0x4D),
    }

    /** Waits for Windows programs at the socket [path] from now on. False if Android refuses. */
    external fun listen(path: String): Boolean

    /** Where to show pictures, or null while the app has no window. */
    external fun setSurface(surface: Surface?, width: Int, height: Int)

    /** Whether games that draw fewer pixels than the phone has are drawn larger with clear edges. */
    external fun scaleSharply(on: Boolean)

    /** How many pictures Windows programs have shown since the app started. */
    external fun frames(): Int

    /** Whether the player sees ordinary windows now, not a game. They are for touching, like a page. */
    external fun showsWindows(): Boolean

    /** Moves the mouse to a place in the layer from [setSurface]. */
    external fun moveTo(x: Float, y: Float)

    fun moveBy(x: Int, y: Int) = input(0, x, y, 0)

    fun press(button: Button, down: Boolean) = input(2, button.ordinal, if (down) 1 else 0, 0)

    fun press(key: Key, down: Boolean) = input(3, key.code, key.scan, if (down) 1 else 0)

    /** Turns the mouse wheel, away from the player when [steps] is above 0. */
    fun turnWheel(steps: Int) = input(4, steps * 120, 0, 0)

    /** See InputKind in screen_protocol.h. */
    private external fun input(kind: Int, b: Int, c: Int, d: Int)
}
