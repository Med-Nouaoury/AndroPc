package com.andropc.app.play

import android.app.ActivityManager
import android.app.Application
import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.hardware.display.DisplayManager
import android.os.Bundle
import android.util.Log
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.viewModels
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.viewModelScope
import com.andropc.app.engine.KeptLog
import com.andropc.app.engine.PlayState
import com.andropc.app.engine.Windows
import com.andropc.app.library.Cover
import com.andropc.app.library.Covers
import com.andropc.app.library.Game
import com.andropc.app.library.installedStore
import com.andropc.app.pe.CpuArch
import com.andropc.app.plan.Problem
import com.andropc.app.plan.LibraryCheck
import com.andropc.app.plan.Redistributable
import com.andropc.app.ui.PlayScreen
import java.io.File
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible

/** What [Windows.chooseWays] found out, for tools/visit.py. */
private const val WAYS_LOG = "ways.txt"

/** The same while it is still being written, for a visit that ends too early. */
private const val WAYS_SO_FAR = "ways-so-far.txt"

/** Shows a running Windows program, or one of the app's own tests when no program is given. */
class PlayActivity : ComponentActivity() {
    private val model: PlayViewModel by viewModels()
    private lateinit var controllers: Controllers

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val auto = intent.getStringArrayExtra(AUTO).orEmpty().mapTo(mutableSetOf(), AutoSetting::valueOf)
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.attributes = window.attributes.apply {
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        val folder = intent.getStringExtra(FOLDER)
        val program = intent.getStringExtra(PROGRAM)
        val measures = intent.getBooleanExtra(SPEED, false)
        val setup = intent.getBooleanExtra(SETUP, false)
        model.start(folder, program, intent.getStringExtra(GAME), auto, measures, setup, intent.getBooleanExtra(WAYS, false))
        val title = intent.getStringExtra(TITLE)
        controllers = Controllers(applicationContext, { model.options.value }, onBackPressedDispatcher::onBackPressed)
        // Sticks then come as soon as they move, instead of once for every picture of the app.
        window.decorView.requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_JOYSTICK)
        lifecycleScope.launch { model.menu.collect { if (it) release() } }
        lifecycleScope.launch {
            combine(model.options, model.hold, ::Pair).collect { (options, hold) ->
                Screen.smoothen(options.smoothHertz(applicationContext, hold))
                val hertz = options.screenHertz(hold).toFloat()
                if (window.attributes.preferredRefreshRate != hertz) window.attributes = window.attributes.apply { preferredRefreshRate = hertz }
            }
        }
        setContent {
            PlayScreen(model, title, measures, setup, controllers.first, onClose = ::finish) { GameView(it) }
        }
    }

    override fun onStart() {
        super.onStart()
        controllers.start()
    }

    override fun onStop() {
        controllers.stop()
        super.onStop()
    }

    override fun onDestroy() {
        controllers.close()
        super.onDestroy()
    }

    /** Whether keys and sticks are for the game, and not for the app's own pages. */
    private val gameListens get() = model.state.value !is PlayState.Ended && !model.menu.value

    /** Real controllers and keyboards on USB or Bluetooth. Android's own keyboard goes through [TypingView]. */
    override fun dispatchKeyEvent(event: KeyEvent) = controllers.passMenu(event) ||
        (gameListens && (controllers.pass(event) || Keyboard.pass(event))) || super.dispatchKeyEvent(event)

    override fun dispatchGenericMotionEvent(event: MotionEvent) =
        (gameListens && controllers.pass(event)) || super.dispatchGenericMotionEvent(event)

    /** Nobody would say when the player lets go of what was held. */
    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) release()
    }

    private fun release() {
        controllers.release()
        Keyboard.release()
    }

    companion object {
        private const val FOLDER = "folder"
        private const val PROGRAM = "program"
        private const val GAME = "game"
        private const val TITLE = "title"
        private const val AUTO = "auto"
        private const val SPEED = "speed"
        private const val SETUP = "setup"
        private const val WAYS = "ways"

        /** [auto] is what the app knows about the game and the phone, without what it learned from play. */
        fun forGame(context: Context, folder: String, game: Game, auto: Set<AutoSetting>): Intent =
            Intent(context, PlayActivity::class.java).putExtra(FOLDER, folder).putExtra(PROGRAM, game.scan.executable)
                .putExtra(GAME, game.id).putExtra(TITLE, game.title)
                .putExtra(AUTO, auto.map { it.name }.toTypedArray())

        /** Runs a setup program, which finds the files it needs beside it. */
        fun forSetup(context: Context, file: File): Intent = Intent(context, PlayActivity::class.java)
            .putExtra(FOLDER, file.parent).putExtra(PROGRAM, file.name).putExtra(TITLE, file.name).putExtra(SETUP, true)

        /** The check of what games need, or with [speed] how fast the engine is. */
        fun forTest(context: Context, speed: Boolean = false): Intent = Intent(context, PlayActivity::class.java).putExtra(SPEED, speed)

        /** See [Windows.chooseWays]. */
        fun forWays(context: Context): Intent = Intent(context, PlayActivity::class.java).putExtra(WAYS, true)
    }
}

class PlayViewModel(app: Application) : AndroidViewModel(app) {
    private val store = OptionStore(app)
    private val history = PlayHistory(app)
    private var gameId: String? = null
    private var auto = emptySet<AutoSetting>()
    private val learned = LearnedStore(app)
    @Volatile private lateinit var windows: Windows
    private val mutableState = MutableStateFlow<PlayState>(PlayState.Starting)
    val state: StateFlow<PlayState> = mutableState
    private val mutableOptions = MutableStateFlow(PlayOptions())

    /** Whether the menu is open over the game. */
    val menu = MutableStateFlow(false)

    /** Those for the controls and the bar also change a running game. */
    val options: StateFlow<PlayOptions> = mutableOptions

    /** See [Conductor.hold]. */
    private val mutableHold = MutableStateFlow(0)
    val hold: StateFlow<Int> = mutableHold
    private var conductor = Conductor()
    private val recorder = SessionRecorder(app)
    private val mutableCover = MutableStateFlow<Cover?>(null)
    val cover: StateFlow<Cover?> = mutableCover

    /** How fast this session was so far. */
    val speed = SessionSpeed()

    /** How many pictures the app had shown when the game was started. */
    private val mutableBefore = MutableStateFlow(Screen.frames())
    val framesBefore: StateFlow<Int> = mutableBefore
    private var savedSeconds = 0

    /** What the game was found to need, for its first start in this session. */
    private var begin = emptySet<AutoSetting>()
    private var started = false

    fun start(folder: String?, program: String?, game: String?, auto: Set<AutoSetting>, measures: Boolean, setup: Boolean, ways: Boolean) {
        if (started) return
        started = true
        gameId = game
        GraphicsMemory.forget()
        ToldMemory.forget()
        PlacedMemory.forget()
        LargestMemory.forget()
        SleepingMemory.forget()
        LaterMemory.forget()
        UploadMemory.forget()
        ChipNotes.forget()
        Presses.take()
        Complaints.forget()
        LargeBuffers.forget()
        ChipStops.forget()
        this.auto = auto
        val options = store.forGame(game, auto)
        mutableOptions.value = if (setup) options.forSetup() else options
        val app = getApplication<Application>()
        val version = app.packageManager.getPackageInfo(app.packageName, 0).versionName
        if (folder != null && !setup) begin = game?.let(learned::forStart).orEmpty()
        recorder.about = "app $version, ${mutableOptions.value}, automatic $auto, learned $begin"
        windows = Windows(getApplication(), mutableOptions.value, auto)
        if (game != null) viewModelScope.launch(Dispatchers.IO) { mutableCover.value = Covers(getApplication()).load(game) }
        viewModelScope.launch(Dispatchers.IO) {
            val show = { state: PlayState ->
                if (state is PlayState.Starting) {
                    mutableBefore.value = Screen.frames()
                    recorder.driver = windows.driverName
                }
                mutableState.update { if (it is PlayState.Stopping) it else state }
            }
            val end = runInterruptible {
                when {
                    setup -> windows.install(File(folder!!), program!!, show).also { installedStore(getApplication()).add(it.installed.orEmpty()) }
                    folder != null && program != null -> KeptLog(File(app.filesDir, KeptLog.FOLDER)).use { play(File(folder), program, it, show) }
                    ways -> windows.chooseWays(show) { File(app.filesDir, WAYS_SO_FAR).writeText(it) }.also { File(app.filesDir, WAYS_LOG).writeText(it.log) }
                    measures -> windows.speedTest(show)
                    else -> windows.needsTest(show, NeedsStore(getApplication())::write)
                }
            }
            Log.i("AndroPC", "ended: ${end.passed}\n${end.log}")
            saveTime()
            recorder.finish(gameId, if (state.value is PlayState.Stopping) "by the player" else "${end.findings?.problem ?: "without a known reason"}, exit code ${end.exitCode ?: "none"}")
            mutableState.value = end
        }
    }

    /** Starts the game, and again in other ways while it ends too early for a reason that the app knows an answer to. */
    private fun play(folder: File, program: String, kept: KeptLog, show: (PlayState) -> Unit): PlayState.Ended {
        var attempt = Attempt(begin)
        val earlier = StringBuilder()
        windows = Windows(getApplication(), options.value, auto + attempt.auto)
        val memory = ActivityManager.MemoryInfo().also { getApplication<Application>().getSystemService(ActivityManager::class.java).getMemoryInfo(it) }
        if (options.value.makesRoom(memory.totalMem, auto + attempt.auto)) {
            show(PlayState.MakingRoom)
            RoomService.makeRoom(getApplication())?.let { recorder.note("made room: $it") }
            if (state.value is PlayState.Stopping) return PlayState.Ended(false, "stopped before the start")
        }
        while (true) {
            mutableBefore.value = Screen.frames()
            val secondsBefore = speed.seconds
            Screen.scaleSharply(options.value.sharpWith(auto + attempt.auto))
            conductor = Conductor(if (options.value.steady) attempt.auto else emptySet(), options.value.shading) { Log.i("AndroPC", "conductor: $it") }
            val started = attempt
            learn = { if (speed.seconds - secondsBefore >= Recovery.WORKS_SECONDS) learn(started) }
            // What was answered by starting again is over.
            ChipStops.forget()
            val restarts = AtomicBoolean()
            val startTime = System.nanoTime()
            val watching = watchGame(started, secondsBefore, restarts)
            val ended = try {
                conduct(conductor)
                windows.play(folder, program, attempt.libraries, kept, attempt.explains, show)
            } finally {
                watching.cancel()
                synchronized(conductor) {
                    conducting?.cancel()
                    Live.orders = Orders()
                }
            }
            val believes = Recovery.believes(ended.findings?.problem, speed.seconds - secondsBefore, (System.nanoTime() - startTime) / 1_000_000_000)
            val end = if (believes) ended else ended.copy(findings = ended.findings?.copy(problem = null))
            val result = end.copy(log = "$earlier${end.log}", retried = earlier.isNotEmpty())
            learn()
            learn = {}
            val works = speed.seconds - secondsBefore >= Recovery.WORKS_SECONDS
            if ((works && !restarts.get()) || state.value is PlayState.Stopping) return result
            val crashed = (end.findings?.problem as? Problem.Crash)?.let { it.program ?: program.substringAfterLast('/') }
            // The game may have been started by a small program of another kind.
            val is64Bit = crashed != null && folder.walkTopDown().maxDepth(4).find { it.name.equals(crashed, ignoreCase = true) }
                ?.let(LibraryCheck::read)?.arch == CpuArch.X86_64
            val needs = LargeBuffers.needs + chipNeeds() - attempt.auto
            val next = if (needs.isNotEmpty()) attempt.copy(auto = attempt.auto + needs) else Recovery.next(end.findings?.problem, attempt, options.value, is64Bit, windows.otherDriver, auto) { names ->
                val arch = LibraryCheck.read(File(folder, program))?.arch
                arch != null && Redistributable.find(folder, names, arch).isNotEmpty()
            }
            if (next == null) {
                // What was learned does not help any more, or never did. A short game without a problem says nothing about that,
                // nor does one that says it is not content: the phone may only be short of memory today.
                // Only how large the game's buffers are does not change.
                if (end.findings?.problem != null && end.findings.problem != Problem.Refused) gameId?.let { learned.save(it, attempt.auto intersect LargeBuffers.settings) }
                return result
            }
            val why = if (needs.isNotEmpty()) "it needs $needs" else "${end.findings?.problem}, exit code ${end.exitCode ?: "none"}"
            earlier.append(end.log).append("== it ended too early: $why. Next try: $next\n")
            recorder.again(gameId, why, "$next")
            attempt = next
            windows = Windows(getApplication(), options.value, auto + attempt.auto)
            // From here on, [stop] reaches the new one.
            if (state.value is PlayState.Stopping) return result
            show(PlayState.Retrying)
        }
    }

    /** Remembers what this start of the game has shown so far. Nothing while no game runs. */
    @Volatile
    private var learn: () -> Unit = {}

    private fun learn(attempt: Attempt) = synchronized(conductor) {
        val before = attempt.auto.find { it in AutoSetting.learnedPictures }
        val picture = Recovery.pictureAfter(speed, options.value, auto + (attempt.auto intersect setOf(AutoSetting.PC_SCREEN)), before, conductor)
        // What was found out with one size of the picture says little about another.
        val conducted = if (picture == before) conductor.learned else emptySet()
        gameId?.let { learned.save(it, attempt.auto - AutoSetting.learnedPictures - AutoSetting.conducted + setOfNotNull(picture) + conducted + LargeBuffers.needs + chipNeeds()) }
    }

    /** What the next start has to change because the graphics chip stopped in this one. */
    private fun chipNeeds() = setOfNotNull(if (ChipStops.seen) windows.otherDriver else null)

    /**
     * Starts the game again as soon as it uses a buffer that is too large for the chip's usual way, because parts of its
     * pictures would be missing. Games do that while they start. One that is already being played goes on, and only its next
     * start is another. The same when the graphics chip stopped: the game would only stand still.
     */
    private fun watchGame(attempt: Attempt, secondsBefore: Int, restarts: AtomicBoolean) = viewModelScope.launch(Dispatchers.IO) {
        while (true) {
            val loads = speed.seconds - secondsBefore < Recovery.WORKS_SECONDS
            // The app's own tests of the driver may end badly too. That is their answer, and not the game's.
            val needs = if (windows.gameRuns) chipNeeds() + (if (loads) LargeBuffers.needs else emptySet()) - attempt.auto else emptySet()
            if (needs.isNotEmpty()) {
                if (loads) restarts.set(true)
                // At once, because it is a fact, and Android or the player may close the app before the game has ended.
                gameId?.let {
                    learned.save(it, learned.of(it) + needs)
                    if (ChipStops.seen) learned.sure(it)
                }
                if (loads) windows.stopForRestart("it needs $needs")
                return@launch
            }
            delay(500)
        }
    }

    private var conducting: Job? = null

    /** Watches the game that starts now, and changes how it draws. */
    private fun conduct(conductor: Conductor) {
        Live.orders = conductor.orders
        mutableHold.value = conductor.hold
        conducting = viewModelScope.launch(Dispatchers.Default) {
            var time = System.nanoTime()
            var frames = Screen.frames()
            while (true) {
                delay(250)
                val now = System.nanoTime()
                val shown = Screen.frames()
                synchronized(conductor) {
                    ensureActive()
                    val orders = when {
                        !options.value.steady -> Orders()
                        // The menu over the game says nothing about it, nor do ordinary windows.
                        menu.value || Screen.showsWindows() -> Live.orders
                        else -> conductor.step((now - time) / 1e9, shown - frames, Meters.chipBusy(), Live.canShade, Meters.chipClock())
                    }
                    if (orders != Live.orders) Live.orders = orders
                    mutableHold.value = if (options.value.steady) conductor.hold else 0
                }
                time = now
                frames = shown
            }
        }
    }

    fun change(options: PlayOptions) {
        mutableOptions.value = options
        store.saveFor(gameId, options, auto)
    }

    /** Called once every second until the game shows its first picture. */
    fun wait(numbers: Numbers) {
        if (state.value !is PlayState.Starting || recorder.driver.isEmpty()) return
        recorder.waiting(numbers)
        gameId?.let { viewModelScope.launch(Dispatchers.IO) { recorder.save(it) } }
    }

    /** Called once every second while the game shows pictures. */
    fun count(numbers: Numbers) {
        speed.add(numbers.pictures, numbers.gpu)
        recorder.add(numbers, Live.orders)
        // Every second, because Android may end the app without asking, and the last ones then tell why.
        gameId?.let { viewModelScope.launch(Dispatchers.IO) { recorder.save(it) } }
        if (speed.seconds - savedSeconds >= 60) {
            saveTime()
            learn()
        }
    }

    @Synchronized
    private fun saveTime() {
        val seconds = speed.seconds - savedSeconds
        if (seconds > 0) gameId?.let {
            history.add(it, seconds.toLong(), speed.average)
            recorder.save(it)
            recorder.logPower()
        }
        savedSeconds += seconds
    }

    /** Lets the player send how this session went. Null when there is nothing to tell. */
    fun sharing(title: String?): ((Context) -> Unit)? {
        val id = gameId ?: return null
        if (title == null || !recorder.written) return null
        return { SessionReport.share(it, id, title) }
    }

    /** The program ends, and [start] then reports it. */
    fun stop() {
        mutableState.update { if (it is PlayState.Ended) it else PlayState.Stopping }
        thread { windows.stop(explain = true) }
    }

    override fun onCleared() {
        saveTime()
        if (started && state.value !is PlayState.Ended) thread { windows.stop(explain = false) }
    }
}

/** The layer that the pictures of Windows programs go to. */
class GameView(context: Context) : SurfaceView(context), SurfaceHolder.Callback, DisplayManager.DisplayListener {
    private val displays = context.getSystemService(DisplayManager::class.java)

    init {
        holder.addCallback(this)
    }

    /** Turning the phone around changes nothing else that Android would tell. */
    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        displays.registerDisplayListener(this, handler)
        Screen.turn(display.rotation)
    }

    override fun onDetachedFromWindow() {
        displays.unregisterDisplayListener(this)
        super.onDetachedFromWindow()
    }

    override fun onDisplayChanged(id: Int) {
        display?.let { if (it.displayId == id) Screen.turn(it.rotation) }
    }

    override fun onDisplayAdded(id: Int) = Unit

    override fun onDisplayRemoved(id: Int) = Unit

    override fun surfaceCreated(holder: SurfaceHolder) = Unit

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) =
        Screen.setSurface(holder.surface, width, height)

    override fun surfaceDestroyed(holder: SurfaceHolder) = Screen.setSurface(null, 0, 0)
}
