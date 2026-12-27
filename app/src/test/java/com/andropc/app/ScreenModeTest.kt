package com.andropc.app

import com.andropc.app.engine.ScreenMode
import org.junit.Assert.assertEquals
import org.junit.Test

class ScreenModeTest {
    @Test
    fun isWrittenAsWineReadsIt() = assertEquals("1950x900x120", ScreenMode(1950, 900, 120).toString())

    @Test
    fun fillsPhones() {
        assertEquals(ScreenMode(1560, 720, 120), ScreenMode.shapedLike(3120, 1440, 720, 120))
        assertEquals(ScreenMode(1950, 900, 120), ScreenMode.shapedLike(3120, 1440, 900, 120))
        assertEquals(ScreenMode(2340, 1080, 120), ScreenMode.shapedLike(3120, 1440, 1080, 120))
        // Never more rows than the phone has.
        assertEquals(ScreenMode(1600, 720, 90), ScreenMode.shapedLike(1600, 720, 1080, 90))
    }
}
