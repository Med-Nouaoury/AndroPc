package com.andropc.app

import com.andropc.app.play.Screen.Key
import com.andropc.app.play.Stroke
import com.andropc.app.play.TypedText
import com.andropc.app.play.Typing
import com.andropc.app.ui.liftFor
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class TypingTest {
    private fun down(key: Key) = Stroke.OfKey(key, true)
    private fun up(key: Key) = Stroke.OfKey(key, false)

    @Test
    fun typesWithKeysWhereThereAreSome() {
        assertEquals(listOf(down(Key.A), up(Key.A)), Typing.strokes("a"))
        assertEquals(listOf(down(Key.SHIFT), down(Key.A), up(Key.A), up(Key.SHIFT)), Typing.strokes("A"))
        assertEquals(listOf(down(Key.SHIFT), down(Key.N2), up(Key.N2), up(Key.SHIFT)), Typing.strokes("@"))
        assertEquals(listOf(down(Key.ENTER), up(Key.ENTER)), Typing.strokes("\r\n"))
        assertEquals(listOf(Stroke.OfLetter('ع', true), Stroke.OfLetter('ع', false)), Typing.strokes("ع"))
        // All that an American keyboard has.
        for (letter in ' '..'~') assertTrue("$letter", Typing.strokes("$letter").all { it is Stroke.OfKey })
    }

    /** Each step's change, played on a plain text field. */
    @Test
    fun followsWhatTheKeyboardChanges() {
        val field = StringBuilder()
        val typed = TypedText { strokes ->
            var shift = false
            for (stroke in strokes) when (stroke) {
                is Stroke.OfLetter -> if (stroke.down) field.append(stroke.letter)
                is Stroke.OfKey -> when (stroke.key) {
                    Key.SHIFT -> shift = stroke.down
                    // As Windows: a letter of two units goes at once.
                    Key.BACKSPACE -> if (stroke.down && field.isNotEmpty()) field.setLength(field.offsetByCodePoints(field.length, -1))
                    Key.SPACE -> if (stroke.down) field.append(' ')
                    else -> if (stroke.down) field.append(if (shift) stroke.key.name else stroke.key.name.lowercase())
                }
            }
        }
        fun shows(text: String) = assertEquals(text, field.toString())
        typed.compose("h"); shows("h")
        typed.compose("he"); shows("he")
        typed.compose("ha"); shows("ha")
        typed.commit("Hat "); shows("Hat ")
        // What was committed stays, whatever is composed next.
        typed.compose("سل"); shows("Hat سل")
        typed.compose("سلام"); shows("Hat سلام")
        typed.finish()
        typed.commit("x"); shows("Hat سلامx")
        typed.delete(2, 0); shows("Hat سلا")
        typed.compose("😀"); shows("Hat سلا😀")
        typed.compose("😁"); shows("Hat سلا😁")
        typed.commit(""); shows("Hat سلا")
    }

    @Test
    fun keepsTheClickedPlaceAboveTheKeyboard() {
        assertEquals(0, liftFor(900f, 1000, 0))
        assertEquals(0, liftFor(100f, 1000, 600))
        assertEquals(560, liftFor(800f, 1000, 600))
        // Never further than the keyboard is high, where the picture ends.
        assertEquals(600, liftFor(1000f, 1000, 600))
        assertEquals(260, liftFor(null, 1000, 600))
    }
}
