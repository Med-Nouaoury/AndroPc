package com.andropc.app.play

import com.andropc.app.play.Screen.Key

/** A key, or a letter without one, that goes down or up. */
sealed interface Stroke {
    val down: Boolean

    data class OfKey(val key: Key, override val down: Boolean) : Stroke

    data class OfLetter(val letter: Char, override val down: Boolean) : Stroke
}

/** Turns text into what a keyboard would do for it. */
object Typing {
    /**
     * What the American keyboard has, which Windows uses here: the plain letter and the one with Shift. Games often look
     * at the keys themselves, so whatever has one is typed with it.
     */
    private val keys = buildMap {
        for (letter in 'a'..'z') Key.valueOf(letter.uppercase()).let { put(letter, it to false); put(letter.uppercaseChar(), it to true) }
        ")!@#$%^&*(".forEachIndexed { digit, sign -> Key.valueOf("N$digit").let { put('0' + digit, it to false); put(sign, it to true) } }
        for ((key, signs) in listOf(
            Key.MINUS to "-_", Key.EQUALS to "=+", Key.LEFT_BRACKET to "[{", Key.RIGHT_BRACKET to "]}", Key.SEMICOLON to ";:", Key.QUOTE to "'\"",
            Key.GRAVE to "`~", Key.BACKSLASH to "\\|", Key.COMMA to ",<", Key.PERIOD to ".>", Key.SLASH to "/?",
        )) {
            put(signs[0], key to false)
            put(signs[1], key to true)
        }
        put(' ', Key.SPACE to false)
        put('\n', Key.ENTER to false)
        put('\t', Key.TAB to false)
    }

    fun strokes(text: String): List<Stroke> = buildList {
        for (letter in text.replace("\r\n", "\n")) {
            val (key, shift) = keys[letter] ?: run {
                add(Stroke.OfLetter(letter, true))
                add(Stroke.OfLetter(letter, false))
                null to false
            }
            if (key == null) continue
            if (shift) add(Stroke.OfKey(Key.SHIFT, true))
            addAll(strokes(key))
            if (shift) add(Stroke.OfKey(Key.SHIFT, false))
        }
    }

    fun strokes(key: Key) = listOf(Stroke.OfKey(key, true), Stroke.OfKey(key, false))
}

/**
 * Android's keyboards change a text that they believe to share with the app: they take words back, correct and replace
 * them. Only Windows has the text here, so this turns each change into strokes, with [type] called in the right order.
 */
class TypedText(private val type: (List<Stroke>) -> Unit) {
    /** What the keyboard may still change. Windows already shows it. */
    private var open = ""

    fun commit(text: String) {
        replaceOpen(text)
        open = ""
    }

    fun compose(text: String) {
        replaceOpen(text)
        open = text
    }

    fun finish() {
        open = ""
    }

    fun delete(before: Int, after: Int) {
        open = ""
        type(List(before.coerceIn(0, MOST)) { Typing.strokes(Key.BACKSPACE) }.flatten() + List(after.coerceIn(0, MOST)) { Typing.strokes(Key.DELETE) }.flatten())
    }

    private fun replaceOpen(text: String) {
        var same = open.commonPrefixWith(text).length
        // Never between the two halves of one letter.
        if (same > 0 && open[same - 1].isHighSurrogate()) same--
        val old = open.substring(same)
        type(List(old.codePointCount(0, old.length)) { Typing.strokes(Key.BACKSPACE) }.flatten() + Typing.strokes(text.substring(same)))
    }

    private companion object {
        /** Some keyboards ask for "everything" with a huge number. */
        const val MOST = 1000
    }
}
