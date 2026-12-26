package com.andropc.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.view.View
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.PointerInputScope
import androidx.compose.ui.input.pointer.changedToUp
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.andropc.app.R
import com.andropc.app.engine.PlayState
import com.andropc.app.play.Screen
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow
import kotlin.math.hypot
import kotlin.math.roundToInt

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
            if (!isTest) CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) { Controls() }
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

/** A stick that walks, buttons for the main keys, and the rest of the screen moves the mouse. */
@Composable
private fun BoxScope.Controls() {
    Box(Modifier.fillMaxSize().pointerInput(Unit) { mouse() })
    Stick(Modifier.align(Alignment.BottomStart).padding(start = 40.dp, bottom = 28.dp))
    Row(Modifier.align(Alignment.TopStart).padding(start = 40.dp, top = 12.dp), Arrangement.spacedBy(10.dp)) {
        KeyButton("Esc", Screen.Key.ESCAPE)
        KeyButton("Enter", Screen.Key.ENTER)
    }
    Column(
        Modifier.align(Alignment.BottomEnd).padding(end = 40.dp, bottom = 28.dp),
        Arrangement.spacedBy(10.dp), Alignment.End,
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            KeyButton("E", Screen.Key.E)
            KeyButton("F", Screen.Key.F)
            HoldButton(stringResource(R.string.mouse_right)) { Screen.press(Screen.Button.RIGHT, it) }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            KeyButton("Shift", Screen.Key.SHIFT)
            KeyButton("Space", Screen.Key.SPACE)
            HoldButton(stringResource(R.string.mouse_left)) { Screen.press(Screen.Button.LEFT, it) }
        }
    }
}

/** Dragging moves the mouse, a short tap clicks. */
private suspend fun PointerInputScope.mouse() = awaitEachGesture {
    val down = awaitFirstDown()
    var rest = Offset.Zero // Parts of a pixel that Windows has not been told about.
    var distance = 0f
    while (true) {
        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
        if (change.changedToUp()) {
            if (distance < viewConfiguration.touchSlop && change.uptimeMillis - down.uptimeMillis < 300) {
                Screen.press(Screen.Button.LEFT, true)
                Screen.press(Screen.Button.LEFT, false)
            }
            break
        }
        if (!change.pressed) break
        val move = change.position - change.previousPosition
        distance += move.getDistance()
        rest += move
        val x = rest.x.toInt()
        val y = rest.y.toInt()
        if (x != 0 || y != 0) Screen.moveBy(x, y)
        rest -= Offset(x.toFloat(), y.toFloat())
        change.consume()
    }
}

@Composable
private fun Stick(modifier: Modifier) {
    var knob by remember { mutableStateOf(Offset.Zero) }
    val held = remember { mutableSetOf<Screen.Key>() }
    fun hold(keys: Set<Screen.Key>) {
        (held - keys).forEach { Screen.press(it, false) }
        (keys - held).forEach { Screen.press(it, true) }
        held.clear()
        held += keys
    }
    DisposableEffect(Unit) { onDispose { hold(emptySet()) } }
    Box(
        modifier.size(150.dp).clip(CircleShape).background(Color(0x33FFFFFF)).pointerInput(Unit) {
            val radius = size.width / 2f
            awaitEachGesture {
                val down = awaitFirstDown()
                var position = down.position
                while (true) {
                    val away = position - Offset(radius, radius)
                    val length = hypot(away.x, away.y)
                    knob = if (length > radius) away * (radius / length) else away
                    hold(stickKeys(away.x / radius, away.y / radius))
                    val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                    if (!change.pressed) break
                    position = change.position
                    change.consume()
                }
                knob = Offset.Zero
                hold(emptySet())
            }
        },
        contentAlignment = Alignment.Center,
    ) {
        Box(
            Modifier.offset { IntOffset(knob.x.roundToInt(), knob.y.roundToInt()) }
                .size(56.dp).clip(CircleShape).background(Color(0x66FFFFFF)),
        )
    }
}

/** The keys for a stick position, where 1 is the edge of the stick. Down and right count up. */
internal fun stickKeys(x: Float, y: Float): Set<Screen.Key> = buildSet {
    val length = hypot(x, y)
    if (length < 0.25f) return@buildSet
    // Each key covers a bit more than a quarter of the circle, so that corners hold two.
    val part = 0.4f * length
    if (y < -part) add(Screen.Key.W)
    if (y > part) add(Screen.Key.S)
    if (x < -part) add(Screen.Key.A)
    if (x > part) add(Screen.Key.D)
}

@Composable
private fun KeyButton(label: String, key: Screen.Key) = HoldButton(label) { Screen.press(key, it) }

/** Tells Windows when a finger comes down on it and when it leaves. */
@Composable
private fun HoldButton(label: String, onHold: (Boolean) -> Unit) {
    var held by remember { mutableStateOf(false) }
    DisposableEffect(Unit) { onDispose { if (held) onHold(false) } }
    Box(
        Modifier.size(60.dp).clip(CircleShape).background(if (held) Color(0x99F2B544) else Color(0x40FFFFFF))
            .pointerInput(Unit) {
                awaitEachGesture {
                    val down = awaitFirstDown()
                    held = true
                    onHold(true)
                    do {
                        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id }
                        change?.consume()
                    } while (change?.pressed == true)
                    held = false
                    onHold(false)
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Text(label, color = Color.White, fontSize = 13.sp)
    }
}
