package com.andropc.app

import com.andropc.app.play.AutoSetting
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.RoomPlan
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class RoomPlanTest {
    /** A phone where Android can pack [spare] MB of other apps, at [speed] MB per second, once less than [low] MB are free. */
    private fun run(free: Int, spare: Int, speed: Int = 700, low: Int = 1000): Triple<RoomPlan.Step, Int, Long> {
        val plan = RoomPlan(11_084)
        var now = free
        var left = spare
        var held = 0
        var time = 0L
        while (true) {
            assertTrue("$now MB left", now > 500)
            when (val step = plan.step(now, held, time)) {
                RoomPlan.Step.ENOUGH, RoomPlan.Step.NO_MORE -> return Triple(step, now + held, time)
                RoomPlan.Step.WAIT -> time += 15
                RoomPlan.Step.HOLD, RoomPlan.Step.SLOWLY -> {
                    held += 32
                    now -= 32
                    time += if (step == RoomPlan.Step.HOLD) 8 else 23
                }
            }
            if (now < low) {
                val more = minOf(left, speed * 15 / 1000)
                now += more
                left -= more
            }
        }
    }

    @Test
    fun getsAsMuchAsASecondStartFinds() {
        val (step, room, time) = run(free = 2900, spare = 4000)
        assertEquals(RoomPlan.Step.ENOUGH, step)
        assertTrue("$room MB in $time ms", room >= 4900 && time < 8000)
    }

    @Test
    fun stopsSoonWhenNothingMoreComes() {
        val (step, room, time) = run(free = 2900, spare = 500)
        assertEquals(RoomPlan.Step.NO_MORE, step)
        assertTrue("$room MB in $time ms", room in 3300..3400 && time < 5000)
        // Not even slowly for ever.
        assertTrue(run(free = 2900, spare = 4000, speed = 120).third <= RoomPlan.LONGEST + 20)
    }

    @Test
    fun onlyForHeavyGamesOnPhonesThatNeedIt() {
        val heavy = setOf(AutoSetting.HEAVY_GAME)
        assertTrue(PlayOptions().makesRoom(11_600_000_000, heavy))
        assertTrue(PlayOptions().makesRoom(11_600_000_000, setOf(AutoSetting.LEAST_MEMORY)))
        assertFalse(PlayOptions().makesRoom(11_600_000_000, setOf(AutoSetting.LARGE_LISTS)))
        assertFalse(PlayOptions().makesRoom(16_000_000_000, heavy))
        assertFalse(PlayOptions(makeRoom = false).makesRoom(11_600_000_000, heavy))
    }
}
