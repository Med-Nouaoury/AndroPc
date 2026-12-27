package com.andropc.app.play

import android.content.Context

/** When and how long a game was played, and how fast it ran the last time. */
data class Played(val lastTime: Long, val seconds: Long, val pictures: Int?)

class PlayHistory(context: Context) {
    private val store = context.getSharedPreferences("history", Context.MODE_PRIVATE)

    fun of(gameId: String): Played? {
        val last = store.getLong("$gameId.last", 0)
        if (last == 0L) return null
        return Played(last, store.getLong("$gameId.seconds", 0), store.getInt("$gameId.pictures", 0).takeIf { it > 0 })
    }

    fun add(gameId: String, seconds: Long, pictures: Int?) {
        val edit = store.edit()
            .putLong("$gameId.last", System.currentTimeMillis())
            .putLong("$gameId.seconds", store.getLong("$gameId.seconds", 0) + seconds)
        if (pictures != null) edit.putInt("$gameId.pictures", pictures)
        edit.apply()
    }

    fun forget(gameId: String) = store.edit().remove("$gameId.last").remove("$gameId.seconds").remove("$gameId.pictures").apply()
}

/** Adds up the pictures per second of one session. Seconds without a picture are loading, not play. */
class SessionSpeed {
    private var sum = 0L
    private var chipSeconds = 0
    private var busySeconds = 0
    private var chipSum = 0L
    var seconds = 0
        private set
    var lowest = 0
        private set

    val average get() = if (seconds > 0) (sum.toDouble() / seconds + 0.5).toInt() else null

    /** In how much of the time the graphics chip had hardly a pause, from 0 to 1. Null when the phone does not tell. */
    val chipBusy get() = if (chipSeconds > 0) busySeconds.toDouble() / chipSeconds else null

    /** How busy the graphics chip was on average, in percent. Null when the phone does not tell. */
    val chipLoad get() = if (chipSeconds > 0) chipSum.toDouble() / chipSeconds else null

    /** [chip] is how busy the graphics chip was in this second, in percent. */
    fun add(pictures: Int, chip: Int? = null) {
        if (pictures <= 0) return
        if (chip != null) {
            chipSeconds++
            chipSum += chip
            if (chip >= BUSY) busySeconds++
        }
        lowest = if (seconds == 0) pictures else minOf(lowest, pictures)
        sum += pictures
        seconds++
    }

    private companion object {
        /** A game that is held back by the chip still leaves it short pauses between two pictures. */
        const val BUSY = 80
    }
}
