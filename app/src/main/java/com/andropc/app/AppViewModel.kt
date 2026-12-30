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
import com.andropc.app.engine.preparedShaders
import com.andropc.app.library.Cover
import com.andropc.app.library.Covers
import com.andropc.app.library.DocumentNode
import com.andropc.app.library.DriveState
import com.andropc.app.library.Game
import com.andropc.app.library.GameLibrary
import com.andropc.app.library.GameScanner
import com.andropc.app.library.deleteTree
import com.andropc.app.library.installedStore
import com.andropc.app.library.nodeOf
import com.andropc.app.library.pathOf
import com.andropc.app.plan.NeedsReport
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.LearnedStore
import com.andropc.app.play.SessionReport
import com.andropc.app.play.NeedsStore
import com.andropc.app.play.OptionStore
import com.andropc.app.play.PlayHistory
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Played
import com.andropc.app.play.suitedTo
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.util.UUID
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

data class AppState(
    val device: DeviceReport? = null,
    val games: List<Game> = emptyList(),
    val covers: Map<String, Cover> = emptyMap(),
    val played: Map<String, Played> = emptyMap(),
    val learned: Map<String, Set<AutoSetting>> = emptyMap(),
    /** For all games without [ownOptions]. */
    val options: PlayOptions = PlayOptions(),
    val ownOptions: Map<String, PlayOptions> = emptyMap(),
    /** Null until counted. */
    val storage: StorageUse? = null,
    val busy: Boolean = false,
    val engineTest: EngineTest? = null,
    val windowsTest: EngineTest? = null,
    /** Null until this version of the app has checked them. */
    val needs: NeedsReport? = null,
    @StringRes val message: Int? = null,
    /** The setup program in a folder that the player added as if it were a game. */
    val setup: String? = null,
) {
    fun optionsOf(game: Game) = ownOptions[game.id] ?: options.suitedTo(autoOf(game))

    /** For its engine and size, for this phone, and what it turned out to need. */
    fun autoOf(game: Game) = AutoSetting.of(game.scan, device?.gpu) + learned[game.id].orEmpty()
}

/** What the app's own files take, in bytes. */
data class StorageUse(val engine: Long, val windows: Long, val shaders: Long)

class AppViewModel(app: Application) : AndroidViewModel(app) {
    private val library = GameLibrary(File(app.filesDir, "games.json"))
    private val covers = Covers(app)
    private val history = PlayHistory(app)
    private val optionStore = OptionStore(app)
    private val learnedStore = LearnedStore(app)
    private val needsStore = NeedsStore(app)
    private val installedStore = installedStore(app)
    private val resolver = app.contentResolver
    private val lock = Mutex()
    private val mutableState = MutableStateFlow(AppState())
    val state: StateFlow<AppState> = mutableState

    init {
        refreshDevice()
        work {
            try {
                val games = library.load()
                learnFromClosing(games)
                mutableState.update { it.copy(games = games) }
                refreshPlayed()
                games.forEach(::loadCover)
                countBytes(games)
            } catch (_: IOException) {
                say(R.string.error_load)
            }
        }
    }

    /** When Android closes a game, it closes the app with it. So the app finds out at its next start. */
    private fun learnFromClosing(games: List<Game>) = games.forEach { game ->
        val ways = AutoSetting.savingMemory(game.scan)
        if (ways.isNotEmpty()) SessionReport.closedForMemory(getApplication(), game.id)?.let { learnedStore.closed(game.id, it, ways) }
    }

    /** For games from before 0.8.0, which did not count them. */
    private fun countBytes(games: List<Game>) {
        if (games.all { it.scan.bytes != null }) return
        store(games.map { game ->
            if (game.scan.bytes != null) return@map game
            val scan = try {
                GameScanner.scan(nodeOf(resolver, game.folderUri), preferred = game.scan.executable)
            } catch (_: IOException) {
                // Such as a memory card that is not in the phone now. It is tried again the next time.
                null
            } catch (_: SecurityException) {
                null
            }
            if (scan == null) game else game.copy(scan = game.scan.copy(bytes = scan.bytes))
        })
    }

    fun refreshDevice() {
        viewModelScope.launch(Dispatchers.IO) {
            val report = DeviceInspector(getApplication()).inspect()
            mutableState.update { it.copy(device = report) }
        }
    }

    /** What changes while a game runs. */
    fun refreshPlayed() = mutableState.update { state ->
        val ids = state.games.map { it.id }
        state.copy(
            options = optionStore.general,
            ownOptions = ids.mapNotNull { id -> optionStore.own(id)?.let { id to it } }.toMap(),
            learned = ids.associateWith(learnedStore::of),
            played = ids.mapNotNull { id -> history.of(id)?.let { id to it } }.toMap(),
            needs = needsStore.read(),
        )
    }

    /** With no [gameId] for all games. */
    fun setOptions(gameId: String?, options: PlayOptions) {
        optionStore.save(gameId, options)
        refreshPlayed()
    }

    /** Its own options start as a copy of what it used until now. */
    fun setOwnOptions(game: Game, own: Boolean) {
        if (own) optionStore.save(game.id, state.value.optionsOf(game)) else optionStore.forget(game.id)
        refreshPlayed()
    }

    fun rename(game: Game, title: String) = work {
        val name = title.trim()
        if (name.isNotEmpty()) store(state.value.games.map { if (it.id == game.id) it.copy(title = name) else it })
    }

    fun choosePicture(game: Game, picture: Uri) = work {
        try {
            covers.choosePicture(game.id, picture)
            showCover(game)
        } catch (_: IOException) {
            say(R.string.error_picture)
        }
    }

    fun removePicture(game: Game) = work {
        covers.removePicture(game.id)
        showCover(game)
    }

    private fun loadCover(game: Game) {
        if (!covers.hasLooked(game.id)) takeIcon(game)
        showCover(game)
    }

    private fun takeIcon(game: Game) {
        try {
            covers.takeIcon(game.id, nodeOf(resolver, game.folderUri), game.scan)
        } catch (_: IOException) {
            // The library shows the game's first letter instead.
        }
    }

    private fun showCover(game: Game) {
        val cover = covers.load(game.id)
        mutableState.update { it.copy(covers = it.covers + (game.id to cover)) }
    }

    fun countStorage() {
        viewModelScope.launch(Dispatchers.IO) {
            val files = getApplication<Application>().filesDir
            val use = StorageUse(sizeOf(File(files, "wine")), sizeOf(File(files, "windows")) - prepared.drop(1).sumOf(::sizeOf), prepared.sumOf(::sizeOf))
            mutableState.update { it.copy(storage = use) }
        }
    }

    /** What the graphics driver, DXVK and the translator of 64-bit programs prepared. Games make it again while they run, and are less smooth until then. */
    fun clearShaders() {
        viewModelScope.launch(Dispatchers.IO) {
            prepared.forEach { it.deleteRecursively() }
            countStorage()
        }
    }

    /** All but the first are in the Windows folder. */
    private val prepared
        get() = getApplication<Application>().let { listOf(preparedShaders(it), Windows.keptShaders(it), Windows.keptCode(it)) }

    private fun sizeOf(folder: File): Long =
        folder.walkTopDown().onEnter { it == folder || !Files.isSymbolicLink(it.toPath()) }
            .filter { it.isFile && !Files.isSymbolicLink(it.toPath()) }.sumOf { it.length() }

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
            val setup = GameScanner.setupIn(scan)?.let { path -> pathOf(tree.toString())?.let { File(it, path).path } }
            if (setup != null) {
                release(tree.toString())
                return@work mutableState.update { it.copy(setup = setup) }
            }
            val game = Game(UUID.randomUUID().toString(), root.name, tree.toString(), scan)
            if (store(games + game)) loadCover(game)
        } catch (_: IOException) {
            release(tree.toString())
            say(R.string.error_folder)
        } catch (_: SecurityException) {
            say(R.string.error_folder)
        }
    }

    fun setupShown() = mutableState.update { it.copy(setup = null) }

    /** Adds the games that setup programs have installed since the last time. */
    fun addInstalled() = viewModelScope.launch(Dispatchers.IO) {
        if (installedStore.read().isEmpty()) return@launch
        work {
            var games = state.value.games
            val changed = mutableListOf<Game>()
            for (found in installedStore.read()) {
                // A newer version may have been installed over one that is in the library.
                val known = games.find { it.isInstalled && found.folder.startsWith(File(pathOf(it.folderUri)!!)) }
                val folder = known?.folderUri ?: Uri.fromFile(found.folder).toString()
                val scan = try {
                    GameScanner.scan(nodeOf(resolver, folder), preferred = known?.scan?.executable ?: found.program)
                } catch (_: IOException) {
                    null
                } ?: continue
                val game = known?.copy(scan = scan) ?: Game(UUID.randomUUID().toString(), found.title, folder, scan)
                games = games.filter { it.id != game.id } + game
                changed += game
            }
            if (changed.isEmpty() || store(games)) installedStore.clear()
            changed.forEach(::loadCover)
        }
    }

    fun chooseExecutable(game: Game, path: String) = work {
        val scan = try {
            GameScanner.scan(nodeOf(resolver, game.folderUri), preferred = path)
        } catch (_: IOException) {
            null
        }
        if (scan == null) return@work say(R.string.error_folder)
        if (scan.executable != path) return@work say(R.string.error_no_exe)
        val changed = game.copy(scan = scan)
        if (store(state.value.games.map { if (it.id == game.id) it.copy(scan = scan) else it })) {
            takeIcon(changed)
            showCover(changed)
        }
    }

    fun remove(game: Game) = work {
        if (store(state.value.games.filter { it.id != game.id })) {
            if (game.isInstalled) deleteInstalled(game) else release(game.folderUri)
            covers.forget(game.id)
            history.forget(game.id)
            optionStore.forget(game.id)
            learnedStore.forget(game.id)
            refreshPlayed()
        }
    }

    /** Nobody else can reach these files, so they would only take space. */
    private fun deleteInstalled(game: Game) {
        val driveC = Windows.driveC(getApplication())
        val folder = File(pathOf(game.folderUri)!!)
        if (!folder.startsWith(driveC) || DriveState.isShared(folder.relativeTo(driveC).invariantSeparatorsPath)) return
        try {
            deleteTree(folder)
        } catch (_: IOException) {
            say(R.string.error_delete)
        }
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
