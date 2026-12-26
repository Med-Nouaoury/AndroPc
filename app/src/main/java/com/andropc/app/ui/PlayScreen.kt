package com.andropc.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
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
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.andropc.app.R
import com.andropc.app.engine.PlayState
import com.andropc.app.play.Screen
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow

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
    var perSecond by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) {
        while (true) {
            delay(1_000)
            val now = Screen.frames()
            perSecond = now - frames
            frames = now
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
            if (!isTest) Controls()
            Text(
                stringResource(R.string.frames_per_second, perSecond),
                Modifier.align(Alignment.TopCenter).padding(4.dp).background(Color(0x80000000)).padding(horizontal = 6.dp),
                color = Color.White,
                fontSize = 12.sp,
            )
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
            Button(onClick = { clipboard.setPrimaryClip(ClipData.newPlainText("AndroPC", end.log)) }) {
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
