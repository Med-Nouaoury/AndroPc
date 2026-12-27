package com.andropc.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.util.Log
import android.view.View
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.andropc.app.R
import com.andropc.app.engine.PlayState
import com.andropc.app.play.Meters
import com.andropc.app.play.Numbers
import com.andropc.app.play.PlaySettings
import com.andropc.app.play.Screen
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.withContext

@Composable
fun PlayScreen(
    states: StateFlow<PlayState>,
    isTest: Boolean,
    onStop: () -> Unit,
    onClose: () -> Unit,
    gameView: (Context) -> View,
) = AndroPcTheme {
    val state by states.collectAsStateWithLifecycle()
    var stopping by rememberSaveable { mutableStateOf(false) }
    val before = rememberSaveable { Screen.frames() }
    var frames by remember { mutableIntStateOf(Screen.frames()) }
    var numbers by remember { mutableStateOf<Numbers?>(null) }
    val context = LocalContext.current
    val settings = remember { PlaySettings(context) }
    var keyboard by remember { mutableStateOf(settings.keyboard) }
    LaunchedEffect(Unit) {
        val meters = withContext(Dispatchers.IO) { Meters(context.applicationContext) }
        while (true) {
            delay(1_000)
            numbers = withContext(Dispatchers.IO) { meters.read() }
            Log.d("AndroPC", "$numbers")
            frames = Screen.frames()
        }
    }

    Box(Modifier.fillMaxSize().background(Color.Black)) {
        val end = state as? PlayState.Ended
        if (end != null) {
            BackHandler(onBack = onClose)
            Ended(end, isTest, onClose)
            return@Box
        }
        BackHandler { stopping = true }
        AndroidView(gameView, Modifier.fillMaxSize())
        if (frames == before) {
            Column(Modifier.align(Alignment.Center).padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                CircularProgressIndicator()
                Text(startText(state), Modifier.padding(top = 16.dp), color = Color.White)
            }
        } else {
            if (!isTest) {
                val change = { wanted: Boolean ->
                    keyboard = wanted
                    settings.keyboard = wanted
                }
                if (keyboard) KeyboardControls(onPad = { change(false) }) else PadControls(onKeyboard = { change(true) })
            }
            numbers?.let { NumberBar(it, Modifier.align(Alignment.TopCenter)) }
        }
    }
    if (stopping && state !is PlayState.Ended) {
        AlertDialog(
            onDismissRequest = { stopping = false },
            title = { Text(stringResource(R.string.stop_title)) },
            text = { Text(stringResource(R.string.stop_body)) },
            confirmButton = {
                TextButton(onClick = { stopping = false; onStop() }) { Text(stringResource(R.string.stop)) }
            },
            dismissButton = { TextButton(onClick = { stopping = false }) { Text(stringResource(R.string.keep_playing)) } },
        )
    }
}

@Composable
private fun startText(state: PlayState) = when (state) {
    is PlayState.Installing -> stringResource(R.string.engine_installing, state.percent)
    PlayState.MakingWindows -> stringResource(R.string.making_windows)
    PlayState.Stopping -> stringResource(R.string.stopping)
    else -> stringResource(R.string.starting)
}

@Composable
private fun Ended(end: PlayState.Ended, isTest: Boolean, onClose: () -> Unit) {
    val clipboard = LocalContext.current.getSystemService(ClipboardManager::class.java)
    Column(Modifier.fillMaxSize().padding(horizontal = 48.dp, vertical = 20.dp)) {
        Text(
            stringResource(
                when {
                    !isTest -> R.string.game_ended
                    end.passed -> R.string.graphics_passed
                    else -> R.string.engine_failed
                },
            ),
            color = if (isTest && !end.passed) MaterialTheme.colorScheme.error else Color.White,
            style = MaterialTheme.typography.titleMedium,
        )
        Row(Modifier.padding(vertical = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(onClick = { clipboard.setPrimaryClip(ClipData.newPlainText("Playcrest", end.log)) }) {
                Text(stringResource(R.string.engine_copy_log))
            }
            TextButton(onClick = onClose) { Text(stringResource(R.string.close)) }
        }
        Text(
            end.log.takeLast(4_000),
            Modifier.fillMaxWidth().weight(1f).verticalScroll(rememberScrollState(Int.MAX_VALUE)),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace, textDirection = TextDirection.Ltr),
        )
    }
}
