package com.andropc.app

import com.andropc.app.play.Screen.Key.A
import com.andropc.app.play.Screen.Key.D
import com.andropc.app.play.Screen.Key.S
import com.andropc.app.play.Screen.Key.W
import com.andropc.app.play.stickKeys
import org.junit.Assert.assertEquals
import org.junit.Test

class StickKeysTest {
    @Test
    fun turnsDirectionsIntoKeys() {
        assertEquals(emptySet<Any>(), stickKeys(0.1f, 0.1f))
        assertEquals(setOf(W), stickKeys(0f, -1f))
        assertEquals(setOf(S), stickKeys(0.1f, 0.8f))
        assertEquals(setOf(A), stickKeys(-0.5f, 0f))
        assertEquals(setOf(W, D), stickKeys(0.7f, -0.7f))
        assertEquals(setOf(S, A), stickKeys(-2f, 2f))
    }
}
