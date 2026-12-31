package com.andropc.app.play

import android.app.Service
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.os.Binder
import android.os.Bundle
import android.os.IBinder
import android.os.Process
import android.os.ResultReceiver
import android.os.SharedMemory
import android.system.ErrnoException
import android.util.Log
import java.io.File
import java.io.IOException
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/** What the phone could give before and after room was made, and how much was [held] for a moment for that. In MB. */
data class Room(val before: Int, val after: Int, val held: Int, val milliseconds: Long, val why: String) {
    override fun toString() = "$before to $after MB, held $held, ${"%.1f".format(java.util.Locale.ROOT, milliseconds / 1000.0)} s, $why"
}

/**
 * A heavy game needs almost all of a phone's memory. Android first keeps what other apps have left there, and only begins to
 * pack and close them when the game is loading: then both want the processor, and a game was closed in its first start that
 * ran in the second, because the first had made room for it. So the app makes that room before the game starts. It asks for
 * memory in small pieces, as a game would, and gives all of it back.
 *
 * That happens in a process of its own, which Android ends before the app if it finds that this is too much.
 */
class RoomService : Service() {
    override fun onBind(intent: Intent): IBinder {
        @Suppress("DEPRECATION") val answer = intent.getParcelableExtra<ResultReceiver>(ANSWER)
        thread {
            val (held, why) = hold()
            answer?.send(0, Bundle().apply {
                putInt(HELD, held)
                putString(WHY, why)
            })
        }
        return Binder()
    }

    /** A process without a task would stay for a while, with the memory that every app needs. */
    override fun onDestroy() = Process.killProcess(Process.myPid())

    private fun hold(): Pair<Int, String> {
        val start = System.nanoTime()
        val pieces = ArrayList<Pair<SharedMemory, ByteBuffer>>()
        var why = "nothing known about the memory"
        try {
            val plan = RoomPlan(memory("MemTotal") ?: return 0 to why)
            while (true) {
                val free = memory("MemAvailable") ?: break
                when (val step = plan.step(free, pieces.size * PIECE_MB, (System.nanoTime() - start) / 1_000_000)) {
                    RoomPlan.Step.HOLD -> pieces += piece()
                    RoomPlan.Step.SLOWLY -> {
                        pieces += piece()
                        Thread.sleep(PAUSE)
                    }
                    RoomPlan.Step.WAIT -> Thread.sleep(PAUSE)
                    RoomPlan.Step.ENOUGH, RoomPlan.Step.NO_MORE -> {
                        why = if (step == RoomPlan.Step.ENOUGH) "enough" else "no more"
                        break
                    }
                }
            }
        } catch (e: ErrnoException) {
            why = "refused: ${e.message}"
        } finally {
            for ((memory, buffer) in pieces) {
                SharedMemory.unmap(buffer)
                memory.close()
            }
        }
        return pieces.size * PIECE_MB to why
    }

    /** Memory only counts once something was written to every page of it. */
    private fun piece(): Pair<SharedMemory, ByteBuffer> {
        val memory = SharedMemory.create("room", PIECE_MB shl 20)
        val buffer = memory.mapReadWrite()
        for (page in 0 until buffer.capacity() step PAGE) buffer.put(page, 1)
        return memory to buffer
    }

    companion object {
        private const val ANSWER = "answer"
        private const val HELD = "held"
        private const val WHY = "why"
        private const val PIECE_MB = 32
        private const val PAGE = 4096
        private const val PAUSE = 15L

        private fun memory(name: String) = try {
            megabytesIn(File("/proc/meminfo").readText(), listOf(name)).single()
        } catch (_: IOException) {
            null
        }

        /** Takes up to [RoomPlan.LONGEST] milliseconds, and nothing when there is room already. Null when the phone does not tell. */
        fun makeRoom(context: Context): Room? {
            val before = memory("MemAvailable") ?: return null
            val total = memory("MemTotal") ?: return null
            if (before >= RoomPlan(total).wanted) return Room(before, before, 0, 0, "enough before")
            val start = System.nanoTime()
            val done = CountDownLatch(1)
            var held = 0
            var why = "Android ended it"
            val answer = object : ResultReceiver(null) {
                override fun onReceiveResult(code: Int, data: Bundle) {
                    held = data.getInt(HELD)
                    why = data.getString(WHY).orEmpty()
                    done.countDown()
                }
            }
            val connection = object : ServiceConnection {
                override fun onServiceConnected(name: ComponentName, service: IBinder) = Unit
                override fun onServiceDisconnected(name: ComponentName) = done.countDown()
                override fun onBindingDied(name: ComponentName) = done.countDown()
                override fun onNullBinding(name: ComponentName) = done.countDown()
            }
            // Android would otherwise keep that process as carefully as the app that waits for it.
            val flags = Context.BIND_AUTO_CREATE or Context.BIND_NOT_PERCEPTIBLE
            val intent = Intent(context, RoomService::class.java).putExtra(ANSWER, answer)
            try {
                if (!context.bindService(intent, flags, { it.run() }, connection)) return Room(before, before, 0, 0, "Android refused")
                if (!done.await(RoomPlan.LONGEST + 5_000, TimeUnit.MILLISECONDS)) why = "no answer"
            } finally {
                context.unbindService(connection)
            }
            // Linux takes a moment to give back what a process had.
            Thread.sleep(400)
            return Room(before, memory("MemAvailable") ?: before, held, (System.nanoTime() - start) / 1_000_000, why).also { Log.i("AndroPC", "made room: $it") }
        }
    }
}

/** Decides step by step how much to hold on a phone with [total] MB. */
internal class RoomPlan(private val total: Int) {
    enum class Step { HOLD, SLOWLY, WAIT, ENOUGH, NO_MORE }

    /**
     * On a phone with 11,084 MB for Linux, a game of 8 GB was closed or stood still when it began with 3,400 to 3,900 MB, and
     * went on for longest with 4,500 to 4,800.
     */
    val wanted = total * 45 / 100

    private var most = 0
    private var mostAt = 0L
    private var narrow = false

    /** [free]: what Android could give at this moment. [held]: what this has taken until then. [time] in milliseconds since the start. */
    fun step(free: Int, held: Int, time: Long): Step {
        // What will be there when everything is given back. It only grows while Android packs and closes other things.
        val room = free + held
        if (!narrow && free < total / 10) {
            narrow = true
            most = room
            mostAt = time
        }
        if (room >= most + NOTABLE) {
            most = room
            mostAt = time
        }
        return when {
            room >= wanted -> Step.ENOUGH
            time >= LONGEST || (narrow && time - mostAt >= STILL) -> Step.NO_MORE
            free < total * 7 / 100 -> Step.WAIT
            narrow -> Step.SLOWLY
            else -> Step.HOLD
        }
    }

    companion object {
        /** In milliseconds. */
        const val LONGEST = 12_000L

        /** Nothing more comes when there was nothing [NOTABLE] for so long. */
        private const val STILL = 1_500L
        private const val NOTABLE = 32
    }
}
