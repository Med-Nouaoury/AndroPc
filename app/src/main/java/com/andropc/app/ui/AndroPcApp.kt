package com.andropc.app.ui

import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.DrawableRes
import androidx.annotation.StringRes
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.NavigationRail
import androidx.compose.material3.NavigationRailItem
import androidx.compose.material3.NavigationRailItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import com.andropc.app.AppState
import com.andropc.app.AppViewModel
import com.andropc.app.R
import com.andropc.app.library.Game
import com.andropc.app.plan.LaunchPlanner
import com.andropc.app.play.PlayActivity

private enum class Tab(@StringRes val label: Int, @DrawableRes val icon: Int) {
    LIBRARY(R.string.tab_library, R.drawable.ic_library),
    SETTINGS(R.string.tab_settings, R.drawable.ic_settings),
    DEVICE(R.string.tab_device, R.drawable.ic_phone),
}

@Composable
fun AndroPcApp(model: AppViewModel = viewModel()) = AndroPcTheme {
    Surface { Screens(model) }
}

@Composable
private fun Screens(model: AppViewModel) {
    val state by model.state.collectAsStateWithLifecycle()
    var tab by rememberSaveable { mutableStateOf(Tab.LIBRARY) }
    var openGameId by rememberSaveable { mutableStateOf<String?>(null) }
    var gameSettings by rememberSaveable { mutableStateOf(false) }
    val openGame = state.games.firstOrNull { it.id == openGameId }
    val snackbar = remember { SnackbarHostState() }
    val context = LocalContext.current
    var adding by rememberSaveable { mutableStateOf(false) }
    AddGame(adding, state.setup, onFolder = model::addFolder, onSetupShown = model::setupShown, onClose = { adding = false })

    // A game or another app may have changed these meanwhile.
    LifecycleResumeEffect(Unit) {
        model.refreshDevice()
        model.refreshPlayed()
        model.addInstalled()
        onPauseOrDispose { }
    }
    LaunchedEffect(state.message) {
        state.message?.let {
            snackbar.showSnackbar(context.getString(it))
            model.messageShown()
        }
    }
    BackHandler(enabled = openGame != null) { openGameId = null }
    BackHandler(enabled = openGame == null && tab != Tab.LIBRARY) { tab = Tab.LIBRARY }

    BoxWithConstraints {
        val wide = maxWidth >= WIDE
        Scaffold(
            snackbarHost = { SnackbarHost(snackbar) },
            bottomBar = { if (!wide && openGame == null) Bar(tab) { tab = it } },
        ) { padding ->
            Row(Modifier.fillMaxSize().padding(padding).consumeWindowInsets(padding)) {
                if (wide && openGame == null) Rail(tab) { tab = it }
                Box(Modifier.weight(1f)) {
                    if (openGame != null) {
                        OpenGame(state, openGame, model, gameSettings, onSettings = { gameSettings = it }, onBack = { openGameId = null })
                    } else {
                        TabPage(tab, state, model, onAdd = { adding = true }) {
                            gameSettings = false
                            openGameId = it.id
                        }
                    }
                    if (state.busy) LinearProgressIndicator(Modifier.fillMaxWidth())
                }
            }
        }
    }
}

@Composable
private fun Bar(tab: Tab, onChoose: (Tab) -> Unit) = NavigationBar(containerColor = MaterialTheme.colorScheme.surfaceContainerLow) {
    val colors = NavigationBarItemDefaults.colors(selectedTextColor = MaterialTheme.colorScheme.onSurface)
    Tab.entries.forEach { item ->
        NavigationBarItem(
            item == tab, { onChoose(item) }, { Icon(painterResource(item.icon), null) }, label = { Text(stringResource(item.label)) }, colors = colors,
        )
    }
}

@Composable
private fun Rail(tab: Tab, onChoose: (Tab) -> Unit) = NavigationRail(containerColor = MaterialTheme.colorScheme.surfaceContainerLow) {
    val colors = NavigationRailItemDefaults.colors(selectedTextColor = MaterialTheme.colorScheme.onSurface)
    Spacer(Modifier.weight(1f))
    Tab.entries.forEach { item ->
        NavigationRailItem(
            item == tab, { onChoose(item) }, { Icon(painterResource(item.icon), null) }, Modifier.padding(vertical = 4.dp),
            label = { Text(stringResource(item.label)) }, colors = colors,
        )
    }
    Spacer(Modifier.weight(1f))
}

@Composable
private fun TabPage(tab: Tab, state: AppState, model: AppViewModel, onAdd: () -> Unit, onOpen: (Game) -> Unit) {
    val context = LocalContext.current
    when (tab) {
        Tab.LIBRARY -> {
            val play = rememberPlay(state.device)
            LibraryScreen(state, onAdd, onOpen) { game ->
                // The game's page says why it cannot start.
                if (state.device?.let { LaunchPlanner.plan(game.scan, it).canStart } == true) play(game) else onOpen(game)
            }
        }
        Tab.SETTINGS -> SettingsScreen(
            state.options, { model.setOptions(null, it) }, state.storage, model::countStorage, model::clearShaders,
        )
        Tab.DEVICE -> DeviceScreen(
            state.device, state.engineTest, model::testEngine, state.windowsTest, model::testWindows,
            state.needs, onCheckNeeds = { context.startActivity(PlayActivity.forTest(context)) },
            onMeasure = { context.startActivity(PlayActivity.forTest(context, speed = true)) },
        )
    }
}

@Composable
private fun OpenGame(state: AppState, game: Game, model: AppViewModel, settings: Boolean, onSettings: (Boolean) -> Unit, onBack: () -> Unit) {
    val own = state.ownOptions[game.id]
    if (settings) {
        GameSettingsScreen(
            game, state.optionsOf(game), own != null, state.autoOf(game),
            onOwn = { model.setOwnOptions(game, it) }, onChange = { model.setOptions(game.id, it) }, onBack = { onSettings(false) },
        )
        return
    }
    GameScreen(
        game, state.covers[game.id], state.played[game.id], state.optionsOf(game), own != null, state.autoOf(game), state.device, state.busy,
        GameActions(
            onBack = onBack,
            onSettings = { onSettings(true) },
            onChoose = { model.chooseExecutable(game, it) },
            onRename = { model.rename(game, it) },
            onPicture = { model.choosePicture(game, it) },
            onNoPicture = { model.removePicture(game) },
            onRemove = { onBack(); model.remove(game) },
        ),
    )
}
