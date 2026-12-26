package com.andropc.app.ui

import android.net.Uri
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.DrawableRes
import androidx.annotation.StringRes
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import com.andropc.app.AppViewModel
import com.andropc.app.R
import com.andropc.app.play.PlayActivity

private val colors = darkColorScheme(
    primary = Color(0xFFF2B544),
    onPrimary = Color(0xFF241A02),
    primaryContainer = Color(0xFFF2B544),
    onPrimaryContainer = Color(0xFF241A02),
    secondaryContainer = Color(0xFF2B3440),
    onSecondaryContainer = Color(0xFFF2B544),
    background = Color(0xFF0E1217),
    onBackground = Color(0xFFE8ECF1),
    surface = Color(0xFF0E1217),
    onSurface = Color(0xFFE8ECF1),
    onSurfaceVariant = Color(0xFFA6B0BD),
    surfaceContainer = Color(0xFF161C24),
    surfaceContainerHigh = Color(0xFF1D2530),
    outline = Color(0xFF5B6776),
    error = Color(0xFFFF8A73),
)

private enum class Tab(@StringRes val label: Int, @DrawableRes val icon: Int) {
    LIBRARY(R.string.tab_library, R.drawable.ic_library),
    DEVICE(R.string.tab_device, R.drawable.ic_phone),
}

@Composable
fun AndroPcTheme(content: @Composable () -> Unit) = MaterialTheme(colorScheme = colors, content = content)

@Composable
fun AndroPcApp(model: AppViewModel = viewModel()) = AndroPcTheme {
    Surface { Screens(model) }
}

@Composable
private fun Screens(model: AppViewModel) {
    val state by model.state.collectAsStateWithLifecycle()
    var tab by rememberSaveable { mutableStateOf(Tab.LIBRARY) }
    var openGameId by rememberSaveable { mutableStateOf<String?>(null) }
    val openGame = state.games.firstOrNull { it.id == openGameId }
    val snackbar = remember { SnackbarHostState() }
    val context = LocalContext.current
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        if (uri != null) model.addFolder(uri)
    }

    // Free storage may have changed while the app was in the background.
    LifecycleResumeEffect(Unit) {
        model.refreshDevice()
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

    Scaffold(
        snackbarHost = { SnackbarHost(snackbar) },
        bottomBar = {
            if (openGame == null) {
                NavigationBar {
                    Tab.entries.forEach { item ->
                        NavigationBarItem(
                            selected = tab == item,
                            onClick = { tab = item },
                            icon = { Icon(painterResource(item.icon), contentDescription = null) },
                            label = { Text(stringResource(item.label)) },
                        )
                    }
                }
            }
        },
        floatingActionButton = {
            if (openGame == null && tab == Tab.LIBRARY && !state.busy) {
                ExtendedFloatingActionButton(onClick = { picker.launch(null) }) {
                    Text(stringResource(R.string.add_game))
                }
            }
        },
    ) { padding ->
        Box(Modifier.padding(padding)) {
            when {
                openGame != null -> GameScreen(
                    game = openGame,
                    device = state.device,
                    busy = state.busy,
                    onBack = { openGameId = null },
                    onChoose = { model.chooseExecutable(openGame, it) },
                    onRemove = {
                        openGameId = null
                        model.remove(openGame)
                    },
                )
                tab == Tab.LIBRARY -> LibraryScreen(state.games, state.busy) { openGameId = it.id }
                else -> DeviceScreen(
                    state.device, state.engineTest, model::testEngine, state.windowsTest, model::testWindows,
                    onTestGraphics = { context.startActivity(PlayActivity.forTest(context)) },
                )
            }
            if (state.busy) {
                Column(Modifier.fillMaxWidth()) { LinearProgressIndicator(Modifier.fillMaxWidth()) }
            }
        }
    }
}

@Composable
fun SpecRow(label: String, value: String) {
    Row(Modifier.fillMaxWidth().padding(vertical = 8.dp)) {
        Text(label, Modifier.weight(0.4f), color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(value, Modifier.weight(0.6f))
    }
}

@Composable
fun SectionTitle(text: String) {
    Text(
        text,
        Modifier.padding(top = 24.dp, bottom = 4.dp),
        style = MaterialTheme.typography.titleMedium,
        color = MaterialTheme.colorScheme.primary,
    )
}
