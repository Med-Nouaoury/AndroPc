package com.andropc.app.play

import android.view.Surface
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicInteger

/** The screen of the Windows side: its pictures come in here and touches go back. */
object Screen {
    init {
        System.loadLibrary("andropc")
    }

    enum class Button { LEFT, RIGHT, MIDDLE }

    /** Windows' code for a key, and the key's place on the keyboard, which many games read instead. */
    enum class Key(val code: Int, val scan: Int) {
        Q(0x51, 0x10), W(0x57, 0x11), E(0x45, 0x12), R(0x52, 0x13), T(0x54, 0x14), Y(0x59, 0x15), U(0x55, 0x16), I(0x49, 0x17), O(0x4F, 0x18),
        P(0x50, 0x19), A(0x41, 0x1E), S(0x53, 0x1F), D(0x44, 0x20), F(0x46, 0x21), G(0x47, 0x22), H(0x48, 0x23), J(0x4A, 0x24), K(0x4B, 0x25),
        L(0x4C, 0x26), Z(0x5A, 0x2C), X(0x58, 0x2D), C(0x43, 0x2E), V(0x56, 0x2F), B(0x42, 0x30), N(0x4E, 0x31), M(0x4D, 0x32),
        N1(0x31, 0x02), N2(0x32, 0x03), N3(0x33, 0x04), N4(0x34, 0x05), N5(0x35, 0x06),
        N6(0x36, 0x07), N7(0x37, 0x08), N8(0x38, 0x09), N9(0x39, 0x0A), N0(0x30, 0x0B),
        ENTER(0x0D, 0x1C), ESCAPE(0x1B, 0x01), BACKSPACE(0x08, 0x0E), TAB(0x09, 0x0F),
        SPACE(0x20, 0x39), SHIFT(0xA0, 0x2A), CONTROL(0xA2, 0x1D), CAPS_LOCK(0x14, 0x3A),
        MINUS(0xBD, 0x0C), EQUALS(0xBB, 0x0D), LEFT_BRACKET(0xDB, 0x1A), RIGHT_BRACKET(0xDD, 0x1B), SEMICOLON(0xBA, 0x27), QUOTE(0xDE, 0x28),
        GRAVE(0xC0, 0x29), BACKSLASH(0xDC, 0x2B), COMMA(0xBC, 0x33), PERIOD(0xBE, 0x34), SLASH(0xBF, 0x35),
        F1(0x70, 0x3B), F2(0x71, 0x3C), F3(0x72, 0x3D), F4(0x73, 0x3E), F5(0x74, 0x3F), F6(0x75, 0x40), F7(0x76, 0x41), F8(0x77, 0x42),
        F9(0x78, 0x43), F10(0x79, 0x44), F11(0x7A, 0x57), F12(0x7B, 0x58),
        RIGHT_SHIFT(0xA1, 0x36), RIGHT_CONTROL(0xA3, 0x11D), ALT(0xA4, 0x38), RIGHT_ALT(0xA5, 0x138),
        INSERT(0x2D, 0x152), DELETE(0x2E, 0x153), HOME(0x24, 0x147), END(0x23, 0x14F), PAGE_UP(0x21, 0x149), PAGE_DOWN(0x22, 0x151),
        // The arrows share their place with the number pad, and 0x100 tells them apart.
        UP(0x26, 0x148), DOWN(0x28, 0x150), LEFT(0x25, 0x14B), RIGHT(0x27, 0x14D),
        NUM0(0x60, 0x52), NUM1(0x61, 0x4F), NUM2(0x62, 0x50), NUM3(0x63, 0x51), NUM4(0x64, 0x4B), NUM5(0x65, 0x4C), NUM6(0x66, 0x4D),
        NUM7(0x67, 0x47), NUM8(0x68, 0x48), NUM9(0x69, 0x49), NUM_DOT(0x6E, 0x53), NUM_PLUS(0x6B, 0x4E), NUM_MINUS(0x6D, 0x4A),
        NUM_TIMES(0x6A, 0x37), NUM_DIVIDE(0x6F, 0x135),
    }

    /** Waits for Windows programs at the socket [path] from now on. False if Android refuses. */
    external fun listen(path: String): Boolean

    /** Where to show pictures, or null while the app has no window. */
    external fun setSurface(surface: Surface?, width: Int, height: Int)

    /** Which way the phone is held, from Display.getRotation(). Pictures turned that way cost the graphics chip less. */
    external fun turn(rotation: Int)

    /** Whether games that draw fewer pixels than the phone has are drawn larger with clear edges. */
    external fun scaleSharply(on: Boolean)

    /** Shows one more picture between every two of a game, on a screen that changes [hertz] times each second. 0 ends that. */
    external fun smoothen(hertz: Int)

    /** How many pictures Windows programs have shown since the app started. */
    external fun frames(): Int

    /** How many more the app has shown between them. */
    external fun between(): Int

    /** Whether the player sees ordinary windows now, not a game. They are for touching, like a page. */
    external fun showsWindows(): Boolean

    /** Moves the mouse to a place in the layer from [setSurface]. */
    external fun moveTo(x: Float, y: Float)

    fun moveBy(x: Int, y: Int) = input(0, x, y, 0)

    fun press(button: Button, down: Boolean) {
        Presses.add(down)
        input(2, button.ordinal, if (down) 1 else 0, 0)
    }

    fun press(key: Key, down: Boolean) {
        Presses.add(down)
        input(3, key.code, key.scan, if (down) 1 else 0)
    }

    /** For a UTF-16 unit that no key has. Windows then gives it to the program just as if one had. */
    fun press(letter: Char, down: Boolean) = input(5, letter.code, 0, if (down) 1 else 0)

    /** Turns the mouse wheel, away from the player when [steps] is above 0. */
    fun turnWheel(steps: Int) = input(4, steps * 120, 0, 0)

    /** Tells Windows that the controller with this [number] changed in the [memory] that both share. See pads.h. */
    external fun announcePad(memory: ByteBuffer, number: Int)

    /** See InputKind in screen_protocol.h. */
    private external fun input(kind: Int, b: Int, c: Int, d: Int)
}

/**
 * How often the player has pressed something: a button of a controller, a key, or the screen as a mouse. Pictures alone do
 * not say that somebody plays, because a loading screen has them too.
 */
object Presses {
    private val count = AtomicInteger()

    fun add(down: Boolean) {
        if (down) count.incrementAndGet()
    }

    /** Those since the last call. */
    fun take(): Int = count.getAndSet(0)
}
