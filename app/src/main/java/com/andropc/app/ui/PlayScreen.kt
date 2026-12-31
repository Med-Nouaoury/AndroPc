package com.andropc.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.util.Log
import android.view.View
import android.view.inputmethod.InputMethodManager
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.ime
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.hapticfeedback.HapticFeedback
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.andropc.app.R
import com.andropc.app.engine.PlayState
import com.andropc.app.library.Cover
import com.andropc.app.play.Bar
import com.andropc.app.play.Controls
import com.andropc.app.play.GameMessage
import com.andropc.app.play.Meters
import com.andropc.app.play.Numbers
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.PlayViewModel
import com.andropc.app.play.Recovery
import com.andropc.app.play.Screen
import com.andropc.app.play.SessionSpeed
import com.andropc.app.play.TypingView
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.dropWhile
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.withContext

/** With no [title] it is the check of what games need. */
@Composable
fun PlayScreen(
    model: PlayViewModel, title: String?, measures: Boolean, setup: Boolean, realController: StateFlow<Boolean>, onClose: () -> Unit, gameView: (Context) -> View,
) = AndroPcTheme {
    val state by model.state.collectAsStateWithLifecycle()
    val options by model.options.collectAsStateWithLifecycle()
    val cover by model.cover.collectAsStateWithLifecycle()
    val menu by model.menu.collectAsStateWithLifecycle()
    val holdsController by realController.collectAsStateWithLifecycle()
    val before by model.framesBefore.collectAsStateWithLifecycle()
    var frames by remember { mutableIntStateOf(Screen.frames()) }
    var numbers by remember { mutableStateOf<Numbers?>(null) }
    var windows by remember { mutableStateOf(false) }
    var typing by remember { mutableStateOf(false) }
    // Where the player last clicked, usually into the field to type in. It has to stay in sight above the keyboard.
    var clicked by remember { mutableStateOf<Float?>(null) }
    val context = LocalContext.current
    val end = state as? PlayState.Ended
    LaunchedEffect(end != null) {
        if (end != null) return@LaunchedEffect
        val meters = withContext(Dispatchers.IO) { Meters(context.applicationContext) }
        while (true) {
            delay(1_000)
            val now = withContext(Dispatchers.IO) { meters.read() }
            Log.d("AndroPC", "$now")
            numbers = now
            frames = Screen.frames()
            // The pictures of ordinary windows say nothing about the game.
            if (frames > before && state !is PlayState.MakingWindows && !windows) model.count(now) else if (frames == before) model.wait(now)
        }
    }

    LaunchedEffect(Unit) {
        while (true) {
            windows = Screen.showsWindows()
            delay(200)
        }
    }

    Box(Modifier.fillMaxSize().background(Color.Black)) {
        if (end != null) {
            BackHandler(onBack = onClose)
            Ended(end, title, measures, cover, model.speed, model.sharing(title), onClose)
            return@Box
        }
        BackHandler { model.menu.value = !menu }
        AndroidKeyboard(typing) { typing = false }
        val keyboard = WindowInsets.ime.getBottom(LocalDensity.current)
        var height by remember { mutableIntStateOf(0) }
        val lift = Modifier.fillMaxSize().onSizeChanged { height = it.height }.offset { IntOffset(0, -liftFor(clicked, height, keyboard)) }
        AndroidView(gameView, lift)
        // While it makes Windows, the app may test its graphics driver, which draws too.
        if (frames <= before || state is PlayState.MakingWindows || state is PlayState.Stopping) {
            Loading(state, title, cover)
        } else {
            if (title != null) Box(lift) { TouchControls(options, windows, holdsController, { typing = true }, { clicked = it.y }) { model.menu.value = true } }
            // Ordinary windows only change when something happens in them, so their speed says nothing.
            if (options.bar != Bar.NONE && !windows) {
                numbers?.let {
                    NumberBar(it, options.bar == Bar.SPEED, Modifier.align(Alignment.TopCenter)) {
                        model.change(options.copy(bar = if (options.bar == Bar.ALL) Bar.SPEED else Bar.ALL))
                    }
                }
            }
        }
        AnimatedVisibility(menu, enter = fadeIn(), exit = fadeOut()) {
            GameMenu(
                title, options, setup, onChange = model::change, onClose = { model.menu.value = false }, onKeyboard = { model.menu.value = false; typing = true },
                onStop = { model.menu.value = false; model.stop() },
            )
        }
    }
}

/** Shows Android's keyboard while [open]. The player can also close it in the way of every app. */
@Composable
private fun AndroidKeyboard(open: Boolean, onClosed: () -> Unit) {
    val density = LocalDensity.current
    val insets = WindowInsets.ime
    val closed by rememberUpdatedState(onClosed)
    var view by remember { mutableStateOf<TypingView?>(null) }
    AndroidView({ TypingView(it).also { made -> view = made } }, Modifier.size(1.dp))
    LaunchedEffect(open, view) {
        val target = view ?: return@LaunchedEffect
        val keyboards = target.context.getSystemService(InputMethodManager::class.java)
        if (!open) return@LaunchedEffect
        target.requestFocus()
        keyboards.showSoftInput(target, 0)
        try {
            snapshotFlow { insets.getBottom(density) > 0 }.dropWhile { !it }.first { !it }
        } finally {
            target.clearFocus()
            keyboards.hideSoftInputFromWindow(target.windowToken, 0)
        }
        closed()
    }
}

/** How far the picture moves up, in pixels, so that the place at [clicked] is seen above a [keyboard] of that height. */
internal fun liftFor(clicked: Float?, height: Int, keyboard: Int): Int {
    if (keyboard <= 0) return 0
    val seen = height - keyboard
    return ((clicked ?: (height / 2f)) - seen * 0.6f).toInt().coerceIn(0, keyboard)
}

private object NoTouch : HapticFeedback {
    override fun performHapticFeedback(hapticFeedbackType: HapticFeedbackType) = Unit
}

@Composable
private fun TouchControls(
    options: PlayOptions, windows: Boolean, holdsController: Boolean, onKeyboard: () -> Unit, onClick: (Offset) -> Unit, onMenu: () -> Unit,
) {
    val touch = if (options.vibration) LocalHapticFeedback.current else NoTouch
    val size = options.buttonSize / 100f
    // Fading each part by itself is much cheaper than drawing all of them to a picture first.
    Box(
        Modifier.fillMaxSize().graphicsLayer {
            alpha = options.buttonOpacity / 100f
            compositingStrategy = CompositingStrategy.ModulateAlpha
        },
    ) {
        CompositionLocalProvider(LocalHapticFeedback provides touch, LocalMouseSpeed provides options.mouseSpeed / 100f) {
            when {
                windows || options.controls == Controls.TOUCH -> WindowControls(onMenu, onKeyboard, onClick)
                // Its buttons do the same, and the picture stays free.
                holdsController -> PictureControls(options.controls == Controls.KEYBOARD, onMenu, onKeyboard)
                options.controls == Controls.KEYBOARD -> KeyboardControls(size, onMenu)
                else -> PadControls(size, onMenu)
            }
        }
    }
}

/** What can be changed while the game goes on, at the side so that the effect is in sight. */
@Composable
private fun GameMenu(
    title: String?, options: PlayOptions, setup: Boolean, onChange: (PlayOptions) -> Unit, onClose: () -> Unit, onKeyboard: () -> Unit, onStop: () -> Unit,
) {
    var stopping by remember { mutableStateOf(false) }
    Box(Modifier.fillMaxSize().background(Color(0x66000000)).pointerInput(Unit) { detectTapGestures { onClose() } }) {
        Surface(
            Modifier.align(Alignment.CenterEnd).fillMaxHeight().width(380.dp).pointerInput(Unit) { detectTapGestures { } },
            color = MaterialTheme.colorScheme.surface.copy(alpha = 0.96f),
        ) {
            Column(Modifier.verticalScroll(rememberScrollState()).padding(16.dp), Arrangement.spacedBy(12.dp)) {
                Text(title ?: stringResource(R.string.needs_title), style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (stopping) {
                    Text(stringResource(R.string.stop_body), color = MaterialTheme.colorScheme.onSurfaceVariant)
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        SideButton(stringResource(R.string.stop), Modifier.weight(1f), color = MaterialTheme.colorScheme.error, onClick = onStop)
                        SideButton(stringResource(R.string.cancel), Modifier.weight(1f)) { stopping = false }
                    }
                } else {
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        MainButton(stringResource(R.string.resume), Modifier.weight(1f), R.drawable.ic_play, onClick = onClose)
                        SideButton(stringResource(R.string.stop), color = MaterialTheme.colorScheme.error) { stopping = true }
                    }
                }
                if (title != null) {
                    SideButton(stringResource(R.string.keyboard), Modifier.fillMaxWidth(), R.drawable.ic_keyboard, onClick = onKeyboard)
                }
                if (title != null && !setup) {
                    Panel { ControlRows(options, onChange) }
                    Panel {
                        SmoothRow(options, onChange)
                        BarRow(options, onChange)
                    }
                    Text(
                        stringResource(R.string.menu_note), Modifier.padding(horizontal = 6.dp),
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
        }
    }
}

/** The game's icon and name while Windows starts. */
@Composable
private fun Loading(state: PlayState, title: String?, cover: Cover?) = Box(Modifier.fillMaxSize()) {
    val name = title ?: stringResource(R.string.needs_title)
    if (title != null) GameArt(cover, title, Modifier.fillMaxSize(), 0.dp)
    Box(Modifier.fillMaxSize().background(Color(0xB30A0E18)))
    Column(Modifier.align(Alignment.Center).padding(24.dp), Arrangement.spacedBy(12.dp), Alignment.CenterHorizontally) {
        if (title != null) GameIcon(cover, title, 96.dp) else Image(painterResource(R.drawable.ic_logo), null, Modifier.size(130.dp))
        Text(name, style = MaterialTheme.typography.headlineMedium, color = Color.White, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(startText(state), color = Color(0xCCFFFFFF))
        val message by GameMessage.text.collectAsStateWithLifecycle()
        message?.let {
            Text(
                stringResource(R.string.last_message, "\u2068$it\u2069"), Modifier.widthIn(max = 560.dp), Color.White,
                textAlign = TextAlign.Center, maxLines = 6, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.bodyMedium,
            )
        }
        if (state is PlayState.Installing) {
            LinearProgressIndicator({ state.percent / 100f }, Modifier.padding(top = 6.dp).width(260.dp))
        } else {
            CircularProgressIndicator(Modifier.padding(top = 6.dp).size(30.dp), strokeWidth = 3.dp)
        }
    }
    Text(
        stringResource(R.string.menu_hint), Modifier.align(Alignment.BottomCenter).padding(16.dp),
        style = MaterialTheme.typography.bodySmall, color = Color(0x99FFFFFF),
    )
}

@Composable
private fun startText(state: PlayState) = when (state) {
    is PlayState.Installing -> stringResource(R.string.engine_installing, state.percent)
    PlayState.MakingWindows -> stringResource(R.string.making_windows)
    PlayState.MakingRoom -> stringResource(R.string.making_room)
    is PlayState.Adding -> stringResource(R.string.adding, state.part.label)
    PlayState.Retrying -> stringResource(R.string.retrying)
    PlayState.Stopping -> stringResource(R.string.stopping)
    else -> stringResource(R.string.starting)
}

/** Why a game ended before it could be played, in the player's words as far as possible. */
@Composable
private fun Reason(end: PlayState.Ended) {
    val problem = end.findings?.problem
    val message = end.findings?.message
    if (problem == null && message == null) return
    Column(
        Modifier.widthIn(max = 640.dp).fillMaxWidth().clip(MaterialTheme.shapes.medium).background(MaterialTheme.colorScheme.surfaceContainer)
            .border(1.dp, MaterialTheme.colorScheme.outlineVariant, MaterialTheme.shapes.medium).padding(14.dp),
        Arrangement.spacedBy(6.dp),
    ) {
        if (problem != null) Text(problem.text(), style = MaterialTheme.typography.bodyLarge)
        if (message != null) {
            Text(
                stringResource(R.string.last_message, "\u2068$message\u2069"), style = MaterialTheme.typography.bodyMedium, maxLines = 4, overflow = TextOverflow.Ellipsis,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        if (end.retried) Text(stringResource(R.string.retried), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

@Composable
private fun Ended(end: PlayState.Ended, title: String?, measures: Boolean, cover: Cover?, speed: SessionSpeed, onShare: ((Context) -> Unit)?, onClose: () -> Unit) {
    val context = LocalContext.current
    val clipboard = LocalContext.current.getSystemService(ClipboardManager::class.java)
    // The measured numbers are nowhere else.
    var showLog by rememberSaveable { mutableStateOf(measures) }
    val scheme = MaterialTheme.colorScheme
    Column(
        Modifier.fillMaxSize().background(scheme.background).padding(horizontal = 40.dp, vertical = 20.dp),
        Arrangement.spacedBy(14.dp, Alignment.CenterVertically), Alignment.CenterHorizontally,
    ) {
        Row(Modifier.widthIn(max = 640.dp).fillMaxWidth(), Arrangement.spacedBy(16.dp), Alignment.CenterVertically) {
            if (title != null) GameIcon(cover, title, 56.dp)
            Column(Modifier.weight(1f)) {
                if (title != null) Text(title, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text(
                    stringResource(
                        when {
                            end.installed?.isEmpty() == true -> R.string.setup_none
                            end.installed != null -> R.string.setup_done
                            title != null -> R.string.game_ended
                            measures -> if (end.passed) R.string.speed_done else R.string.speed_failed
                            end.passed -> R.string.needs_passed
                            else -> R.string.needs_some
                        },
                    ),
                    color = scheme.onSurfaceVariant,
                )
            }
        }
        val installed = end.installed
        if (title != null && !showLog && speed.seconds < Recovery.WORKS_SECONDS && installed.isNullOrEmpty()) Reason(end)
        if (!installed.isNullOrEmpty() && !showLog) {
            Panel(Modifier.widthIn(max = 640.dp)) {
                installed.forEach {
                    Text(it.title, Modifier.padding(horizontal = 16.dp, vertical = 12.dp), style = MaterialTheme.typography.titleMedium)
                }
            }
        }
        if (title != null && installed == null && !showLog) {
            Row(Modifier.widthIn(max = 640.dp).fillMaxWidth(), Arrangement.spacedBy(10.dp)) {
                Fact(stringResource(R.string.stat_time), duration(speed.seconds.toLong()), Modifier.weight(1f))
                Fact(stringResource(R.string.stat_speed), speed.average?.let { stringResource(R.string.fps, it) } ?: "–", Modifier.weight(1f))
                Fact(stringResource(R.string.stat_steady), speed.steady?.let { stringResource(R.string.fps, it) } ?: "–", Modifier.weight(1f))
            }
        }
        if (showLog) {
            Text(
                end.log.takeLast(4_000),
                Modifier.fillMaxWidth().weight(1f).clip(MaterialTheme.shapes.medium).background(scheme.surfaceContainer)
                    .border(1.dp, scheme.outlineVariant, MaterialTheme.shapes.medium)
                    .verticalScroll(rememberScrollState(Int.MAX_VALUE)).padding(12.dp),
                color = scheme.onSurfaceVariant,
                style = MaterialTheme.typography.bodySmall.copy(fontFamily = FontFamily.Monospace, textDirection = TextDirection.Ltr),
            )
        }
        Row(Modifier.widthIn(max = 640.dp).fillMaxWidth(), Arrangement.spacedBy(10.dp)) {
            MainButton(stringResource(R.string.close), Modifier.weight(1f), onClick = onClose)
            if (onShare != null && !showLog) SideButton(stringResource(R.string.share_result), icon = R.drawable.ic_share) { onShare(context) }
            else SideButton(stringResource(R.string.engine_copy_log)) { clipboard.setPrimaryClip(ClipData.newPlainText("Playcrest", end.log)) }
            SideButton(stringResource(if (showLog) R.string.hide_log else R.string.show_log)) { showLog = !showLog }
        }
    }
}
