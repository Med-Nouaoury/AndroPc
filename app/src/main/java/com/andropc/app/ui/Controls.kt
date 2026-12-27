package com.andropc.app.ui

import androidx.annotation.StringRes
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.systemGestureExclusion
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.compositionLocalOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.PointerInputScope
import androidx.compose.ui.input.pointer.changedToUp
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.andropc.app.R
import com.andropc.app.play.Screen
import com.andropc.app.play.Screen.Key
import com.andropc.app.play.stickKeys
import kotlinx.coroutines.delay
import kotlin.math.hypot
import kotlin.math.roundToInt

/** What a button on the screen does in Windows. */
internal sealed interface Control {
    data class Press(val label: String, val key: Key) : Control

    /** Dragging a finger that holds it also moves the mouse, to aim while shooting. */
    data class Click(@StringRes val label: Int, val button: Screen.Button) : Control

    data class Wheel(val label: String, val steps: Int) : Control

    /** Changes the right side between [mainKeys] and [moreKeys]. */
    data object More : Control
}

private fun press(label: String, key: Key) = Control.Press(label, key)

internal val menuKeys = listOf(
    listOf(press("Esc", Key.ESCAPE), press("Enter", Key.ENTER), press("⌫", Key.BACKSPACE)),
    listOf(Control.More, press("↑", Key.UP), press("Tab", Key.TAB)),
    listOf(press("←", Key.LEFT), press("↓", Key.DOWN), press("→", Key.RIGHT)),
)

internal val mainKeys = listOf(
    listOf(press("C", Key.C), press("V", Key.V), press("H", Key.H)),
    listOf(Control.Wheel("▲", 1), Control.Wheel("▼", -1), press("G", Key.G)),
    listOf(press("Ctrl", Key.CONTROL), press("Q", Key.Q), press("R", Key.R)),
    listOf(press("E", Key.E), press("F", Key.F), Control.Click(R.string.mouse_right, Screen.Button.RIGHT)),
    listOf(press("Shift", Key.SHIFT), press("Space", Key.SPACE), Control.Click(R.string.mouse_left, Screen.Button.LEFT)),
)

internal val moreKeys = listOf(
    listOf(press("1", Key.N1), press("2", Key.N2), press("3", Key.N3)),
    listOf(press("4", Key.N4), press("5", Key.N5), press("6", Key.N6)),
    listOf(press("7", Key.N7), press("8", Key.N8), press("9", Key.N9)),
    listOf(press("0", Key.N0), press("Z", Key.Z), press("X", Key.X)),
    listOf(press("B", Key.B), press("N", Key.N), press("T", Key.T)),
    listOf(press("Caps", Key.CAPS_LOCK), press("Num\n8", Key.NUM8), press("P", Key.P)),
    listOf(press("Num\n4", Key.NUM4), press("Num\n2", Key.NUM2), press("Num\n6", Key.NUM6)),
)

/** Sizes in dp of the keys at the two sides, which leave a 4:3 part of the screen free. */
internal data class SideStrips(val button: Float, val stick: Float) {
    val width get() = 2 * EDGE + 3 * button + 2 * GAP

    companion object {
        const val EDGE = 5f
        const val GAP = 4f

        /** The space above and below the controls. */
        const val END = 10f
        private const val SMALLEST_BUTTON = 38f

        /** With a [size] below 1 the keys are smaller. There is no room for larger ones. */
        fun of(width: Float, height: Float, size: Float = 1f): SideStrips {
            val strip = (width - height * 4 / 3) / 2
            val room = height - 2 * END
            val largest = minOf((strip - 2 * EDGE - 2 * GAP) / 3, (room - 6 * GAP) / 7, 60f).coerceAtLeast(SMALLEST_BUTTON)
            val button = largest * minOf(size, 1f)
            // The stick shares its side with three rows of buttons.
            val stick = minOf(3 * button + 2 * GAP, room - 3 * (button + GAP) - 2 * GAP, 170f)
            return SideStrips(button, stick)
        }

        /** The space between [rows] of buttons, more where few rows leave some over. */
        fun rowGap(button: Float, rows: Int, height: Float): Float =
            ((height - 2 * END - rows * button) / (rows - 1)).coerceIn(0f, 9f)
    }
}

/**
 * A stick that walks and buttons for the keys of a keyboard, for games that know no controller, at the
 * sides of the screen. Dragging elsewhere moves the mouse.
 */
@Composable
internal fun KeyboardControls(size: Float, onMenu: () -> Unit) = CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
    var more by rememberSaveable { mutableStateOf(false) }
    BoxWithConstraints(Modifier.fillMaxSize()) {
        val height = maxHeight.value
        val sizes = SideStrips.of(maxWidth.value, height, size)
        val speed = LocalMouseSpeed.current
        Box(Modifier.fillMaxSize().pointerInput(speed) { mouse(clicks = true, speed) })
        val spots = remember(maxWidth, maxHeight) { PadLayout(maxWidth.value, maxHeight.value) }
        MenuButton(spots.settings, onMenu)
        val top = Modifier.align(Alignment.TopStart).padding(start = SideStrips.EDGE.dp, top = SideStrips.END.dp)
        Buttons(menuKeys, sizes.button, SideStrips.GAP, top, more) { more = !more }
        Stick(
            Modifier.align(Alignment.BottomStart).padding(start = SideStrips.EDGE.dp, bottom = SideStrips.END.dp)
                .padding(start = ((sizes.width - 2 * SideStrips.EDGE - sizes.stick) / 2).coerceAtLeast(0f).dp)
                .size(sizes.stick.dp),
        )
        val keys = if (more) moreKeys else mainKeys
        val bottom = Modifier.align(Alignment.BottomEnd).padding(end = SideStrips.EDGE.dp, bottom = SideStrips.END.dp)
        // A new set of buttons lets go of the keys that fingers still hold on the old one.
        key(more) {
            Buttons(keys, sizes.button, SideStrips.rowGap(sizes.button, keys.size, height), bottom, more) { more = !more }
        }
    }
}

/**
 * For ordinary windows, which are touched like a page: a tap clicks, holding is the right button, dragging drags,
 * and two fingers scroll.
 */
@Composable
internal fun WindowControls(onMenu: () -> Unit, onKeyboard: () -> Unit, onClick: (Offset) -> Unit) =
    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
        val click by rememberUpdatedState(onClick)
        BoxWithConstraints(Modifier.fillMaxSize()) {
            Box(Modifier.fillMaxSize().pointerInput(Unit) { touchWindows { click(it) } })
            val spots = remember(maxWidth, maxHeight) { PadLayout(maxWidth.value, maxHeight.value) }
            MenuButton(spots.settings, onMenu)
            KeyboardButton(spots.menu, onKeyboard)
        }
    }

/** Leaves the picture free. Dragging still moves the mouse, and with [clicks] a short tap clicks. */
@Composable
internal fun PictureControls(clicks: Boolean, onMenu: () -> Unit, onKeyboard: () -> Unit) =
    CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
        BoxWithConstraints(Modifier.fillMaxSize()) {
            val speed = LocalMouseSpeed.current
            Box(Modifier.fillMaxSize().pointerInput(speed, clicks) { mouse(clicks, speed) })
            val spots = remember(maxWidth, maxHeight) { PadLayout(maxWidth.value, maxHeight.value) }
            MenuButton(spots.settings, onMenu)
            if (clicks) KeyboardButton(spots.menu, onKeyboard)
        }
    }

@Composable
private fun Buttons(
    rows: List<List<Control>>, size: Float, rowGap: Float, modifier: Modifier, more: Boolean, onMore: () -> Unit,
) = Column(modifier, Arrangement.spacedBy(rowGap.dp)) {
    rows.forEach { row ->
        Row(horizontalArrangement = Arrangement.spacedBy(SideStrips.GAP.dp)) {
            row.forEach { control ->
                when (control) {
                    is Control.Press -> HoldButton(control.label, size) { Screen.press(control.key, it) }
                    is Control.Click -> HoldButton(stringResource(control.label), size, movesMouse = true) {
                        Screen.press(control.button, it)
                    }
                    is Control.Wheel -> WheelButton(control, size)
                    Control.More -> HoldButton("•••", size, lit = more) { if (it) onMore() }
                }
            }
        }
    }
}

/** Turns the mouse wheel by one step, and further while a finger stays on it. */
@Composable
private fun WheelButton(wheel: Control.Wheel, size: Float) {
    var held by remember { mutableStateOf(false) }
    LaunchedEffect(held) {
        if (!held) return@LaunchedEffect
        Screen.turnWheel(wheel.steps)
        delay(450)
        while (true) {
            Screen.turnWheel(wheel.steps)
            delay(150)
        }
    }
    HoldButton(stringResource(R.string.mouse_wheel, wheel.label), size) { held = it }
}

/** Tells Windows when a finger comes down on it and when it leaves. */
@Composable
private fun HoldButton(
    label: String, size: Float, movesMouse: Boolean = false, lit: Boolean = false, onHold: (Boolean) -> Unit,
) {
    var held by remember { mutableStateOf(false) }
    val hold by rememberUpdatedState(onHold)
    val touch by rememberUpdatedState(LocalHapticFeedback.current)
    val speed = LocalMouseSpeed.current
    DisposableEffect(Unit) { onDispose { if (held) hold(false) } }
    Box(
        Modifier.size(size.dp).systemGestureExclusion().clip(CircleShape)
            .background(if (held || lit) Color(0x9935DFA8) else Color(0x52101418))
            .border(1.dp, Color(0x59FFFFFF), CircleShape)
            .pointerInput(movesMouse, speed) {
                awaitEachGesture {
                    val down = awaitFirstDown()
                    val mouse = MouseMoves(speed)
                    held = true
                    hold(true)
                    touch.performHapticFeedback(HapticFeedbackType.VirtualKey)
                    do {
                        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id }
                        if (movesMouse && change != null) mouse.add(change.positionChange())
                        change?.consume()
                    } while (change?.pressed == true)
                    held = false
                    hold(false)
                }
            },
        contentAlignment = Alignment.Center,
    ) {
        Text(
            label, color = Color.White, textAlign = TextAlign.Center, softWrap = false,
            fontSize = (if (label.length > 3) 11 else 14).sp, lineHeight = 12.sp,
        )
    }
}

/** How far the mouse goes for a finger, where 1 is just as far. */
internal val LocalMouseSpeed = compositionLocalOf { 1f }

/** Passes movements to Windows in whole pixels and keeps the rest for the next one. */
internal class MouseMoves(private val speed: Float) {
    private var rest = Offset.Zero

    fun add(move: Offset) {
        rest += move * speed
        val x = rest.x.toInt()
        val y = rest.y.toInt()
        if (x != 0 || y != 0) Screen.moveBy(x, y)
        rest -= Offset(x.toFloat(), y.toFloat())
    }
}

/** Dragging moves the mouse. With [clicks] a short tap clicks. */
internal suspend fun PointerInputScope.mouse(clicks: Boolean, speed: Float) = awaitEachGesture {
    val down = awaitFirstDown()
    val mouse = MouseMoves(speed)
    var distance = 0f
    while (true) {
        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
        if (change.changedToUp()) {
            if (clicks && distance < viewConfiguration.touchSlop && change.uptimeMillis - down.uptimeMillis < 300) {
                Screen.press(Screen.Button.LEFT, true)
                Screen.press(Screen.Button.LEFT, false)
            }
            break
        }
        if (!change.pressed) break
        val move = change.positionChange()
        distance += move.getDistance()
        mouse.add(move)
        change.consume()
    }
}

/** See [WindowControls]. */
private suspend fun PointerInputScope.touchWindows(onClick: (Offset) -> Unit) {
    val slop = viewConfiguration.touchSlop
    val double = viewConfiguration.doubleTapTimeoutMillis
    var last = Offset.Zero
    var lastTime = 0L
    awaitEachGesture {
        val down = awaitFirstDown()
        // Fingers are less exact than a mouse, and Windows wants both clicks of two at nearly the same place.
        val again = down.uptimeMillis - lastTime < double && (down.position - last).getDistance() < 4 * slop
        val start = if (again) last else down.position
        Screen.moveTo(start.x, start.y)
        var button: Screen.Button? = null
        var scrolled: Float? = null
        val time = withTimeoutOrNull(viewConfiguration.longPressTimeoutMillis) {
            while (true) {
                val event = awaitPointerEvent()
                val change = event.changes.firstOrNull { it.id == down.id } ?: break
                if (event.changes.count { it.pressed } > 1) {
                    scrolled = 0f
                    break
                }
                if (!change.pressed || (change.position - down.position).getDistance() > slop) break
            }
        }
        val up = currentEvent.changes.none { it.id == down.id && it.pressed }
        if (time == null || up) {
            button = if (time == null) Screen.Button.RIGHT else Screen.Button.LEFT
            Screen.press(button, true)
            Screen.press(button, false)
            if (button == Screen.Button.LEFT) onClick(start)
            last = start
            lastTime = currentEvent.changes.firstOrNull()?.uptimeMillis ?: 0
        } else if (scrolled == null) {
            button = Screen.Button.LEFT
            Screen.press(button, true)
        }
        try {
            while (currentEvent.changes.any { it.pressed }) {
                val event = awaitPointerEvent()
                val change = event.changes.firstOrNull { it.pressed } ?: break
                val travelled = scrolled
                if (travelled != null) {
                    val now = travelled + change.positionChange().y
                    val steps = (now / SCROLL_STEP.dp.toPx()).toInt()
                    if (steps != 0) Screen.turnWheel(steps)
                    scrolled = now - steps * SCROLL_STEP.dp.toPx()
                } else if (!up && time != null) {
                    Screen.moveTo(change.position.x, change.position.y)
                }
                event.changes.forEach { it.consume() }
            }
        } finally {
            if (button == Screen.Button.LEFT && !up) Screen.press(button, false)
        }
    }
}

/** How far two fingers go for one step of the mouse wheel, in dp. */
private const val SCROLL_STEP = 28f

@Composable
private fun Stick(modifier: Modifier) {
    var knob by remember { mutableStateOf(Offset.Zero) }
    val held = remember { mutableSetOf<Key>() }
    fun hold(keys: Set<Key>) {
        (held - keys).forEach { Screen.press(it, false) }
        (keys - held).forEach { Screen.press(it, true) }
        held.clear()
        held += keys
    }
    DisposableEffect(Unit) { onDispose { hold(emptySet()) } }
    Box(
        modifier.systemGestureExclusion().clip(CircleShape).background(Color(0x33101418)).border(1.dp, Color(0x4DFFFFFF), CircleShape).pointerInput(Unit) {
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
