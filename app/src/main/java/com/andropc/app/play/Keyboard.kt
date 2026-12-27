package com.andropc.app.play

import android.content.Context
import android.text.InputType
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import com.andropc.app.play.Screen.Key
import java.util.concurrent.Executors

/** Types into the Windows program in front, from Android's keyboard and from a real one. */
object Keyboard {
    /** Waits when Windows is slower than the player, which must not hold up the app. */
    private val sender = Executors.newSingleThreadExecutor()
    private val held = mutableSetOf<Key>()

    fun type(strokes: List<Stroke>) {
        if (strokes.isEmpty()) return
        sender.execute {
            for (stroke in strokes) when (stroke) {
                is Stroke.OfKey -> Screen.press(stroke.key, stroke.down)
                is Stroke.OfLetter -> Screen.press(stroke.letter, stroke.down)
            }
        }
    }

    /** False when it is no key for Windows, such as those for the volume. */
    fun pass(event: KeyEvent): Boolean {
        if (event.action != KeyEvent.ACTION_DOWN && event.action != KeyEvent.ACTION_UP) return false
        val down = event.action == KeyEvent.ACTION_DOWN
        // Android's keyboard says "A", not "Shift and A".
        val letter = if (event.flags and KeyEvent.FLAG_SOFT_KEYBOARD != 0) event.unicodeChar else 0
        val key = keyOf(event.keyCode)
        when {
            letter in 1..0xFFFF && !letter.toChar().isISOControl() -> if (down) type(Typing.strokes(letter.toChar().toString()))
            key != null -> {
                if (down) held += key else held -= key
                type(listOf(Stroke.OfKey(key, down)))
            }
            else -> return false
        }
        return true
    }

    /** Lets go of the keys that a real keyboard still holds, for example when the player opens the menu. */
    fun release() {
        type(held.map { Stroke.OfKey(it, false) })
        held.clear()
    }

    /** Back stays Android's own: it opens the menu. */
    internal fun keyOf(code: Int): Key? = when (code) {
        in KeyEvent.KEYCODE_A..KeyEvent.KEYCODE_Z -> Key.valueOf(('A' + (code - KeyEvent.KEYCODE_A)).toString())
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> Key.valueOf("N${code - KeyEvent.KEYCODE_0}")
        in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F12 -> Key.valueOf("F${code - KeyEvent.KEYCODE_F1 + 1}")
        in KeyEvent.KEYCODE_NUMPAD_0..KeyEvent.KEYCODE_NUMPAD_9 -> Key.valueOf("NUM${code - KeyEvent.KEYCODE_NUMPAD_0}")
        else -> others[code]
    }

    private val others = mapOf(
        KeyEvent.KEYCODE_ENTER to Key.ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER to Key.ENTER, KeyEvent.KEYCODE_ESCAPE to Key.ESCAPE,
        KeyEvent.KEYCODE_DEL to Key.BACKSPACE, KeyEvent.KEYCODE_FORWARD_DEL to Key.DELETE, KeyEvent.KEYCODE_TAB to Key.TAB,
        KeyEvent.KEYCODE_SPACE to Key.SPACE, KeyEvent.KEYCODE_CAPS_LOCK to Key.CAPS_LOCK,
        KeyEvent.KEYCODE_SHIFT_LEFT to Key.SHIFT, KeyEvent.KEYCODE_SHIFT_RIGHT to Key.RIGHT_SHIFT,
        KeyEvent.KEYCODE_CTRL_LEFT to Key.CONTROL, KeyEvent.KEYCODE_CTRL_RIGHT to Key.RIGHT_CONTROL,
        KeyEvent.KEYCODE_ALT_LEFT to Key.ALT, KeyEvent.KEYCODE_ALT_RIGHT to Key.RIGHT_ALT,
        KeyEvent.KEYCODE_MINUS to Key.MINUS, KeyEvent.KEYCODE_EQUALS to Key.EQUALS, KeyEvent.KEYCODE_LEFT_BRACKET to Key.LEFT_BRACKET,
        KeyEvent.KEYCODE_RIGHT_BRACKET to Key.RIGHT_BRACKET, KeyEvent.KEYCODE_SEMICOLON to Key.SEMICOLON, KeyEvent.KEYCODE_APOSTROPHE to Key.QUOTE,
        KeyEvent.KEYCODE_GRAVE to Key.GRAVE, KeyEvent.KEYCODE_BACKSLASH to Key.BACKSLASH, KeyEvent.KEYCODE_COMMA to Key.COMMA,
        KeyEvent.KEYCODE_PERIOD to Key.PERIOD, KeyEvent.KEYCODE_SLASH to Key.SLASH,
        KeyEvent.KEYCODE_DPAD_UP to Key.UP, KeyEvent.KEYCODE_DPAD_DOWN to Key.DOWN, KeyEvent.KEYCODE_DPAD_LEFT to Key.LEFT,
        KeyEvent.KEYCODE_DPAD_RIGHT to Key.RIGHT, KeyEvent.KEYCODE_INSERT to Key.INSERT, KeyEvent.KEYCODE_MOVE_HOME to Key.HOME,
        KeyEvent.KEYCODE_MOVE_END to Key.END, KeyEvent.KEYCODE_PAGE_UP to Key.PAGE_UP, KeyEvent.KEYCODE_PAGE_DOWN to Key.PAGE_DOWN,
        KeyEvent.KEYCODE_NUMPAD_DOT to Key.NUM_DOT, KeyEvent.KEYCODE_NUMPAD_ADD to Key.NUM_PLUS, KeyEvent.KEYCODE_NUMPAD_SUBTRACT to Key.NUM_MINUS,
        KeyEvent.KEYCODE_NUMPAD_MULTIPLY to Key.NUM_TIMES, KeyEvent.KEYCODE_NUMPAD_DIVIDE to Key.NUM_DIVIDE,
    )
}

/** Nothing to see. While it has the focus, Android's keyboard types into Windows. */
class TypingView(context: Context) : View(context) {
    init {
        isFocusable = true
        isFocusableInTouchMode = true
    }

    override fun onCheckIsTextEditor() = true

    override fun onCreateInputConnection(info: EditorInfo): InputConnection {
        // Suggestions would need the text, and passwords should not go into the keyboard's memory.
        info.inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        info.imeOptions = EditorInfo.IME_ACTION_GO or EditorInfo.IME_FLAG_NO_FULLSCREEN or EditorInfo.IME_FLAG_NO_EXTRACT_UI or
            EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING
        return Connection()
    }

    private inner class Connection : BaseInputConnection(this, false) {
        private val text = TypedText(Keyboard::type)

        override fun commitText(text: CharSequence, newCursorPosition: Int) = true.also { this.text.commit(text.toString()) }

        override fun setComposingText(text: CharSequence, newCursorPosition: Int) = true.also { this.text.compose(text.toString()) }

        override fun finishComposingText() = true.also { text.finish() }

        override fun deleteSurroundingText(beforeLength: Int, afterLength: Int) = true.also { text.delete(beforeLength, afterLength) }

        override fun deleteSurroundingTextInCodePoints(beforeLength: Int, afterLength: Int) = deleteSurroundingText(beforeLength, afterLength)

        override fun performEditorAction(actionCode: Int) = true.also { Keyboard.type(Typing.strokes(Key.ENTER)) }

        // Keyboards without a text to look at send the key itself for "delete".
        override fun getTextBeforeCursor(length: Int, flags: Int): CharSequence = ""

        override fun getTextAfterCursor(length: Int, flags: Int): CharSequence = ""

        override fun sendKeyEvent(event: KeyEvent): Boolean {
            text.finish()
            return Keyboard.pass(event)
        }
    }
}
