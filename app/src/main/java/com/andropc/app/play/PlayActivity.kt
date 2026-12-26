package com.andropc.app.play

import android.app.Application
import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.os.Bundle
import android.util.Log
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
import androidx.lifecycle.viewModelScope
import com.andropc.app.engine.PlayState
import com.andropc.app.engine.Windows
import com.andropc.app.ui.PlayScreen
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible
import java.io.File
import kotlin.concurrent.thread

/** Shows a running Windows program, or the graphics test when no program is given. */
class PlayActivity : ComponentActivity() {
    private val model: PlayViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.attributes = window.attributes.apply {
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
            preferredRefreshRate = PlaySettings(this@PlayActivity).speedLimit.coerceAtLeast(60).toFloat()
        }
        WindowCompat.setDecorFitsSystemWindows(window, false)
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        val folder = intent.getStringExtra(FOLDER)
        val program = intent.getStringExtra(PROGRAM)
        model.start(folder, program)
        setContent {
            PlayScreen(model.state, isTest = program == null, onStop = model::stop, onClose = ::finish) { GameView(it) }
        }
    }

    companion object {
        private const val FOLDER = "folder"
        private const val PROGRAM = "program"

        fun forGame(context: Context, folder: String, program: String): Intent =
            Intent(context, PlayActivity::class.java).putExtra(FOLDER, folder).putExtra(PROGRAM, program)

        fun forTest(context: Context) = Intent(context, PlayActivity::class.java)
    }
}

class PlayViewModel(app: Application) : AndroidViewModel(app) {
    private val windows = Windows(app)
    private val mutableState = MutableStateFlow<PlayState>(PlayState.Starting)
    val state: StateFlow<PlayState> = mutableState
    private var started = false

    fun start(folder: String?, program: String?) {
        if (started) return
        started = true
        viewModelScope.launch(Dispatchers.IO) {
            val show = { state: PlayState -> mutableState.update { if (it is PlayState.Stopping) it else state } }
            val end = runInterruptible {
                if (folder != null && program != null) windows.play(File(folder), program, show) else windows.graphicsTest(show)
            }
            Log.i("AndroPC", "ended: ${end.passed}\n${end.log}")
            mutableState.value = end
        }
    }

    /** The program ends, and [start] then reports it. */
    fun stop() {
        mutableState.update { if (it is PlayState.Ended) it else PlayState.Stopping }
        thread { windows.stop(explain = true) }
    }

    override fun onCleared() {
        if (state.value !is PlayState.Ended) thread { windows.stop(explain = false) }
    }
}

/** The layer that the pictures of Windows programs go to. */
class GameView(context: Context) : SurfaceView(context), SurfaceHolder.Callback {
    init {
        holder.addCallback(this)
    }

    override fun surfaceCreated(holder: SurfaceHolder) = Unit

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) =
        Screen.setSurface(holder.surface, width, height)

    override fun surfaceDestroyed(holder: SurfaceHolder) = Screen.setSurface(null, 0, 0)
}
