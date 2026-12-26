package com.andropc.app

import android.app.Application
import android.content.Intent
import android.net.Uri
import android.util.Log
import androidx.annotation.StringRes
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.andropc.app.device.DeviceInspector
import com.andropc.app.device.DeviceReport
import com.andropc.app.engine.Engine
import com.andropc.app.engine.EngineTest
import com.andropc.app.engine.Windows
import com.andropc.app.library.DocumentNode
import com.andropc.app.library.Game
import com.andropc.app.library.GameLibrary
import com.andropc.app.library.GameScanner
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.io.File
import java.io.IOException
import java.util.UUID

data class AppState(
    val device: DeviceReport? = null,
    val games: List<Game> = emptyList(),
    val busy: Boolean = false,
    val engineTest: EngineTest? = null,
    val windowsTest: EngineTest? = null,
    @StringRes val message: Int? = null,
)

class AppViewModel(app: Application) : AndroidViewModel(app) {
    private val library = GameLibrary(File(app.filesDir, "games.json"))
    private val resolver = app.contentResolver
    private val lock = Mutex()
    private val mutableState = MutableStateFlow(AppState())
    val state: StateFlow<AppState> = mutableState

    init {
        refreshDevice()
        work {
            try {
                val games = library.load()
                mutableState.update { it.copy(games = games) }
            } catch (_: IOException) {
                say(R.string.error_load)
            }
        }
    }

    fun refreshDevice() {
        viewModelScope.launch(Dispatchers.IO) {
            val report = DeviceInspector(getApplication()).inspect()
            mutableState.update { it.copy(device = report) }
        }
    }

    fun testEngine() {
        if (state.value.engineTest?.inProgress == true) return
        mutableState.update { it.copy(engineTest = EngineTest.Running) }
        viewModelScope.launch(Dispatchers.IO) {
            val result = Engine(getApplication()).selfTest()
            Log.i("AndroPC", "engine test: $result")
            mutableState.update { it.copy(engineTest = result) }
        }
    }

    fun testWindows() {
        if (state.value.windowsTest?.inProgress == true) return
        val show = { test: EngineTest -> mutableState.update { it.copy(windowsTest = test) } }
        show(EngineTest.Running)
        viewModelScope.launch(Dispatchers.IO) {
            val result = Windows(getApplication()).selfTest(show)
            Log.i("AndroPC", "windows test: $result")
            show(result)
        }
    }

    fun addFolder(tree: Uri) = work {
        val games = state.value.games
        if (games.any { it.folderUri == tree.toString() }) return@work say(R.string.error_already_added)
        try {
            resolver.takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            val root = DocumentNode.fromTree(resolver, tree)
            val scan = GameScanner.scan(root)
            if (scan == null) {
                release(tree.toString())
                return@work say(R.string.error_no_exe)
            }
            store(games + Game(UUID.randomUUID().toString(), root.name, tree.toString(), scan))
        } catch (_: IOException) {
            release(tree.toString())
            say(R.string.error_folder)
        } catch (_: SecurityException) {
            say(R.string.error_folder)
        }
    }

    fun chooseExecutable(game: Game, path: String) = work {
        val scan = try {
            GameScanner.scan(DocumentNode.fromTree(resolver, Uri.parse(game.folderUri)), preferred = path)
        } catch (_: IOException) {
            null
        }
        if (scan == null) return@work say(R.string.error_folder)
        if (scan.executable != path) return@work say(R.string.error_no_exe)
        store(state.value.games.map { if (it.id == game.id) it.copy(scan = scan) else it })
    }

    fun remove(game: Game) = work {
        if (store(state.value.games.filter { it.id != game.id })) release(game.folderUri)
    }

    fun messageShown() = mutableState.update { it.copy(message = null) }

    private fun store(games: List<Game>): Boolean =
        try {
            library.save(games)
            mutableState.update { it.copy(games = games) }
            true
        } catch (_: IOException) {
            say(R.string.error_save)
            false
        }

    private fun release(folderUri: String) {
        try {
            resolver.releasePersistableUriPermission(
                Uri.parse(folderUri), Intent.FLAG_GRANT_READ_URI_PERMISSION,
            )
        } catch (_: SecurityException) {
            // Android had already dropped it.
        }
    }

    private fun say(@StringRes text: Int) = mutableState.update { it.copy(message = text) }

    /** Library changes run one at a time, off the main thread. */
    private fun work(block: suspend () -> Unit) {
        viewModelScope.launch(Dispatchers.IO) {
            lock.withLock {
                mutableState.update { it.copy(busy = true) }
                try {
                    block()
                } finally {
                    mutableState.update { it.copy(busy = false) }
                }
            }
        }
    }
}
