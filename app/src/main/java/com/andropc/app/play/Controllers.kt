package com.andropc.app.play

import android.content.Context
import android.hardware.input.InputManager
import android.media.AudioAttributes
import android.os.Build
import android.os.CombinedVibration
import android.os.Handler
import android.os.Looper
import android.os.VibrationAttributes
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlin.math.ceil
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * Real controllers on USB or Bluetooth, and those built into game handhelds. Each one counts from its first use on,
 * because some phones say that they have a controller and mean something else. The first takes the place of the one on
 * the screen, and the next three are more players.
 */
class Controllers(private val context: Context, private val options: () -> PlayOptions, private val onMenu: () -> Unit) : InputManager.InputDeviceListener {
    private class Player(val device: InputDevice, val number: Int, val pad: RealPad)

    private val devices = context.getSystemService(InputManager::class.java)
    private val players = ConcurrentHashMap<Int, Player>()
    private val desk = WindowsDesk { options().mouseSpeed / 100f }
    private val keys = PadKeys(desk)
    private val mutableFirst = MutableStateFlow(false)

    /** Whether a real controller has the place of the one on the screen. */
    val first: StateFlow<Boolean> = mutableFirst
    @Volatile private var rumbles = false

    /** False when it is nothing for a game. */
    fun pass(event: KeyEvent): Boolean {
        if (event.action != KeyEvent.ACTION_DOWN && event.action != KeyEvent.ACTION_UP) return false
        val player = playerOf(event.device) ?: return false
        return player.pad.key(event.keyCode, event.action == KeyEvent.ACTION_DOWN)
    }

    fun pass(event: MotionEvent): Boolean {
        if (event.action != MotionEvent.ACTION_MOVE || !event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
        val player = playerOf(event.device) ?: return false
        player.pad.move(event::getAxisValue)
        return true
    }

    /** The button with the maker's sign opens and closes the app's menu, in the menu too. */
    fun passMenu(event: KeyEvent): Boolean {
        if (event.keyCode != KeyEvent.KEYCODE_BUTTON_MODE || !isController(event.device)) return false
        if (event.action == KeyEvent.ACTION_UP) onMenu()
        return true
    }

    /** The game should not go on with what was held when the menu opened. */
    fun release() = players.values.forEach { it.pad.release() }

    private fun playerOf(device: InputDevice?): Player? {
        val pads = Gamepad.all
        if (device == null || pads.isEmpty()) return null
        val player = players[device.id] ?: run {
            if (!isController(device)) return null
            val number = pads.indices.firstOrNull { free -> players.values.none { it.number == free } } ?: return null
            val axes = device.motionRanges.filter { it.isFromSource(InputDevice.SOURCE_JOYSTICK) }.mapTo(mutableSetOf()) { it.axis }
            Player(device, number, RealPad(axes, targetOf(number, pads))).also {
                players[device.id] = it
                mutableFirst.value = players.values.any { player -> player.number == 0 }
            }
        }
        // Windows starts again without them when a game did not work the first time.
        if (!pads[player.number].connected) pads[player.number].connected = true
        // The player may have changed the kind of controls in the menu.
        player.pad.target = targetOf(player.number, pads)
        return player
    }

    private fun targetOf(number: Int, pads: List<Gamepad>): PadTarget =
        if (number == 0 && options().controls == Controls.KEYBOARD) keys else pads[number]

    private fun isController(device: InputDevice?) =
        device != null && !device.isVirtual && device.supportsSource(InputDevice.SOURCE_GAMEPAD) && device.supportsSource(InputDevice.SOURCE_JOYSTICK)

    fun start() {
        devices.registerInputDeviceListener(this, Handler(Looper.getMainLooper()))
        // Those that went away in the meantime.
        (players.keys - devices.inputDeviceIds.toSet()).forEach(::onInputDeviceRemoved)
        rumbles = true
        thread(name = "rumble") { rumble() }
    }

    fun stop() {
        devices.unregisterInputDeviceListener(this)
        rumbles = false
        release()
    }

    fun close() {
        players.keys.toList().forEach(::onInputDeviceRemoved)
        desk.close()
    }

    override fun onInputDeviceAdded(id: Int) = Unit

    /** Android says this in the middle of a game too, for example when the controller's language changes. */
    override fun onInputDeviceChanged(id: Int) = Unit

    override fun onInputDeviceRemoved(id: Int) {
        val player = players.remove(id) ?: return
        player.pad.release()
        if (player.number > 0) Gamepad.all.getOrNull(player.number)?.connected = false
        mutableFirst.value = players.values.any { it.number == 0 }
    }

    /** Windows only writes down how strongly it wants them to shake, so somebody has to look. */
    private fun rumble() {
        val shaken = Array(Gamepad.COUNT) { Pair(0, 0) }
        val since = LongArray(Gamepad.COUNT)
        while (rumbles) {
            Gamepad.all.forEachIndexed { i, pad ->
                val wanted = if (options().vibration) pad.rumble else Pair(0, 0)
                val now = System.nanoTime() / 1_000_000
                if (wanted == shaken[i] && (wanted == Pair(0, 0) || now - since[i] < SHAKE_AGAIN)) return@forEachIndexed
                shaken[i] = wanted
                since[i] = now
                shake(i, wanted.first, wanted.second)
            }
            Thread.sleep(RUMBLE_LOOK)
        }
        shaken.forEachIndexed { i, last -> if (last != Pair(0, 0)) shake(i, 0, 0) }
    }

    private fun shake(number: Int, strong: Int, weak: Int) {
        val device = players.values.find { it.number == number }?.device
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val motors = device?.vibratorManager
            val ids = motors?.vibratorIds ?: intArrayOf()
            if (motors != null && ids.size > 1) {
                if (strong == 0 && weak == 0) return motors.cancel()
                val both = CombinedVibration.startParallel()
                strength(strong)?.let { both.addVibrator(ids[0], it) }
                strength(weak)?.let { both.addVibrator(ids[1], it) }
                val whole = both.combine()
                return if (forGames != null) motors.vibrate(whole, forGames) else motors.vibrate(whole)
            }
        }
        // The phone shakes only for the controller on its own screen.
        val motor = if (device != null) device.vibrator else if (number == 0) phone else return
        if (!motor.hasVibrator()) return
        val effect = strength(maxOf(strong, weak))
        when {
            effect == null -> motor.cancel()
            Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU -> motor.vibrate(effect, forGames!!)
            else -> @Suppress("DEPRECATION") motor.vibrate(effect, AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build())
        }
    }

    /** Many players turn the shaking for touches off in Android. That should not silence their games. */
    private val forGames =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) VibrationAttributes.createForUsage(VibrationAttributes.USAGE_MEDIA) else null

    private val phone: Vibrator by lazy {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) context.getSystemService(VibratorManager::class.java).defaultVibrator
        else @Suppress("DEPRECATION") context.getSystemService(Vibrator::class.java)
    }

    private fun strength(value: Int) =
        if (value == 0) null else VibrationEffect.createOneShot(SHAKE_TIME, ceil(value / 257.0).toInt().coerceIn(1, 255))

    private companion object {
        const val RUMBLE_LOOK = 30L

        /** One shake, and when the next one begins if the game still wants it. A game that crashes stops shaking by itself. */
        const val SHAKE_TIME = 1000L
        const val SHAKE_AGAIN = 800L
    }
}

/** Passes on what a controller does to Windows' keyboard and mouse. [mouseSpeed] is the player's choice. */
private class WindowsDesk(private val mouseSpeed: () -> Float) : Desk {
    private val mover = Executors.newSingleThreadScheduledExecutor { task -> Thread(task, "mouse").apply { isDaemon = true } }
    private var moving: ScheduledFuture<*>? = null
    @Volatile private var speed = Pair(0f, 0f)

    override fun press(key: Screen.Key, down: Boolean) = Keyboard.type(listOf(Stroke.OfKey(key, down)))

    override fun press(button: Screen.Button, down: Boolean) = mover.execute { Screen.press(button, down) }

    override fun look(x: Float, y: Float) {
        speed = Pair(x, y)
        val still = x == 0f && y == 0f
        if (still) {
            moving?.cancel(false)
            moving = null
        } else if (moving == null) {
            var restX = 0f
            var restY = 0f
            moving = mover.scheduleAtFixedRate({
                val step = mouseSpeed() * STEP / 1000f
                restX += speed.first * step
                restY += speed.second * step
                val wholeX = restX.toInt()
                val wholeY = restY.toInt()
                if (wholeX != 0 || wholeY != 0) Screen.moveBy(wholeX, wholeY)
                restX -= wholeX
                restY -= wholeY
            }, 0, STEP, TimeUnit.MILLISECONDS)
        }
    }

    fun close() = mover.shutdown()

    private companion object {
        /** Milliseconds between two moves. */
        const val STEP = 8L
    }
}
