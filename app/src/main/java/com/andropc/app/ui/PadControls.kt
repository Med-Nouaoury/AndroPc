package com.andropc.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.systemGestureExclusion
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.input.pointer.positionChange
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.andropc.app.R
import com.andropc.app.play.Gamepad
import com.andropc.app.play.Gamepad.Button
import com.andropc.app.play.Gamepad.Side
import kotlin.math.hypot
import kotlin.math.roundToInt

private val glass = Color(0x52101418)
private val rim = Color(0x73FFFFFF)

/** The size of a stick's knob, where 1 is its ring. */
private const val KNOB = 0.46f
private val ink = Color(0xE6FFFFFF)

private val letterColors = mapOf(
    Button.A to Color(0xFF6CC24A), Button.B to Color(0xFFEF4B4B), Button.X to Color(0xFF4BA3F2), Button.Y to Color(0xFFF7C331),
)

/** An Xbox controller on the screen. Dragging between its parts moves the mouse, to look around. */
@Composable
internal fun PadControls(onKeyboard: () -> Unit) = CompositionLocalProvider(LocalLayoutDirection provides LayoutDirection.Ltr) {
    val pad = Gamepad.current ?: return@CompositionLocalProvider
    BoxWithConstraints(Modifier.fillMaxSize()) {
        val spots = remember(maxWidth, maxHeight) { PadLayout(maxWidth.value, maxHeight.value) }
        Box(Modifier.fillMaxSize().pointerInput(Unit) { mouse(clicks = false) })

        PadStick(spots.leftStick) { x, y -> pad.move(Side.LEFT, x, y) }
        PadStick(spots.rightStick) { x, y -> pad.move(Side.RIGHT, x, y) }
        Cross(spots.cross, pad)

        val top = 14.dp * spots.unit
        val trigger = RoundedCornerShape(topStart = top * 1.5f, topEnd = top * 1.5f, bottomStart = top, bottomEnd = top)
        PadButton(spots.leftTrigger, trigger, movesMouse = true, onHold = { pad.pull(Side.LEFT, it) }) { Word("LT", 16f * spots.unit) }
        PadButton(spots.rightTrigger, trigger, movesMouse = true, onHold = { pad.pull(Side.RIGHT, it) }) { Word("RT", 16f * spots.unit) }
        PadButton(spots.leftBumper, RoundedCornerShape(50), onHold = { pad.press(Button.LB, it) }) { Word("LB", 14f * spots.unit) }
        PadButton(spots.rightBumper, RoundedCornerShape(50), onHold = { pad.press(Button.RB, it) }) { Word("RB", 14f * spots.unit) }

        spots.letters.forEach { (button, spot) ->
            val color = letterColors.getValue(button)
            PadButton(spot, CircleShape, color, onHold = { pad.press(button, it) }) { held ->
                Word(button.name, 25f * spots.unit, if (held) Color.White else color)
            }
        }
        spots.sticksDown.forEach { (button, spot) ->
            PadButton(spot, CircleShape, onHold = { pad.press(button, it) }) {
                Word(if (button == Button.LEFT_STICK) "LS" else "RS", 12f * spots.unit)
            }
        }
        val view = stringResource(R.string.pad_view)
        val menu = stringResource(R.string.pad_menu)
        PadButton(spots.view, CircleShape, name = view, onHold = { pad.press(Button.VIEW, it) }) { Picture { viewIcon() } }
        PadButton(spots.menu, CircleShape, name = menu, onHold = { pad.press(Button.MENU, it) }) { Picture { menuIcon() } }
        PadButton(spots.keyboard, CircleShape, name = stringResource(R.string.show_keyboard), onHold = { if (!it) onKeyboard() }) {
            Picture { keyboardIcon() }
        }
    }
}

@Composable
private fun Word(text: String, size: Float, color: Color = ink) =
    Text(text, color = color, fontSize = size.sp, fontWeight = FontWeight.Bold, softWrap = false)

@Composable
internal fun Picture(draw: DrawScope.() -> Unit) = Canvas(Modifier.size(18.dp), draw)

private fun Modifier.at(spot: Spot) =
    offset((spot.x - spot.width / 2).dp, (spot.y - spot.height / 2).dp).size(spot.width.dp, spot.height.dp)

/** Tells the game when a finger comes down on it and when it leaves. */
@Composable
internal fun PadButton(
    spot: Spot,
    shape: Shape,
    color: Color = Color.White,
    movesMouse: Boolean = false,
    name: String? = null,
    onHold: (Boolean) -> Unit,
    content: @Composable (held: Boolean) -> Unit,
) {
    var held by remember { mutableStateOf(false) }
    val hold by rememberUpdatedState(onHold)
    val touch = LocalHapticFeedback.current
    DisposableEffect(Unit) { onDispose { if (held) hold(false) } }
    Box(
        Modifier.at(spot).systemGestureExclusion()
            .then(if (name == null) Modifier else Modifier.semantics { contentDescription = name })
            .pointerInput(movesMouse) {
                awaitEachGesture {
                    val down = awaitFirstDown()
                    val mouse = MouseMoves()
                    held = true
                    hold(true)
                    touch.performHapticFeedback(HapticFeedbackType.VirtualKey)
                    try {
                        do {
                            val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id }
                            if (movesMouse && change != null) mouse.add(change.positionChange())
                            change?.consume()
                        } while (change?.pressed == true)
                    } finally {
                        held = false
                        hold(false)
                    }
                }
            }
            .scale(if (held) 0.93f else 1f).clip(shape)
            .background(if (held) color.copy(alpha = 0.6f) else glass)
            .border(1.5.dp, if (held) Color.White else if (color == Color.White) rim else color.copy(alpha = 0.75f), shape),
        contentAlignment = Alignment.Center,
    ) { content(held) }
}

/** Tells where a finger is, with 1 as the edge of the circle, and 0, 0 when it leaves. */
private fun Modifier.follow(move: (Offset) -> Unit) = systemGestureExclusion().pointerInput(Unit) {
    val radius = size.width / 2f
    awaitEachGesture {
        val down = awaitFirstDown()
        var position = down.position
        try {
            while (true) {
                move((position - Offset(radius, radius)) / radius)
                val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id } ?: break
                if (!change.pressed) break
                position = change.position
                change.consume()
            }
        } finally {
            move(Offset.Zero)
        }
    }
}

@Composable
private fun PadStick(spot: Spot, onMove: (Float, Float) -> Unit) {
    var knob by remember { mutableStateOf(Offset.Zero) }
    val move by rememberUpdatedState(onMove)
    DisposableEffect(Unit) { onDispose { move(0f, 0f) } }
    // The knob stays inside the ring.
    val way = 1 - KNOB
    val held = knob != Offset.Zero
    Box(
        Modifier.at(spot).follow { at ->
            val inside = at / way
            val length = hypot(inside.x, inside.y)
            knob = if (length > 1) inside / length else inside
            move(knob.x, knob.y)
        }.clip(CircleShape).background(if (held) glass else Color(0x26101418)).border(1.5.dp, if (held) rim else Color(0x4DFFFFFF), CircleShape),
        contentAlignment = Alignment.Center,
    ) {
        Box(
            Modifier.offset {
                val reach = spot.width.dp.toPx() / 2 * way
                IntOffset((knob.x * reach).roundToInt(), (knob.y * reach).roundToInt())
            }.size((spot.width * KNOB).dp).clip(CircleShape)
                .background(Brush.radialGradient(listOf(Color(if (held) 0xB3FFFFFF else 0x59FFFFFF), Color(if (held) 0x80FFFFFF else 0x2EFFFFFF))))
                .border(1.5.dp, if (held) Color.White else rim, CircleShape),
        )
    }
}

@Composable
private fun Cross(spot: Spot, pad: Gamepad) {
    var held by remember { mutableStateOf(emptySet<Button>()) }
    val touch = LocalHapticFeedback.current
    fun hold(buttons: Set<Button>) {
        (held - buttons).forEach { pad.press(it, false) }
        (buttons - held).forEach { pad.press(it, true) }
        if ((buttons - held).isNotEmpty()) touch.performHapticFeedback(HapticFeedbackType.VirtualKey)
        held = buttons
    }
    DisposableEffect(Unit) { onDispose { hold(emptySet()) } }
    Canvas(Modifier.at(spot).follow { hold(crossButtons(it.x, it.y)) }) {
        val side = size.width
        val arm = side * 0.34f
        val from = (side - arm) / 2
        val to = from + arm
        val shape = Path().apply {
            val corner = CornerRadius(arm * 0.22f)
            val across = Path().apply { addRoundRect(androidx.compose.ui.geometry.RoundRect(0f, from, side, to, corner)) }
            val up = Path().apply { addRoundRect(androidx.compose.ui.geometry.RoundRect(from, 0f, to, side, corner)) }
            op(across, up, androidx.compose.ui.graphics.PathOperation.Union)
        }
        drawPath(shape, glass)
        for ((button, way) in arrows) {
            val middle = center + way * (side / 2 - arm * 0.55f)
            if (button in held) drawCircle(Color(0x99FFFFFF), arm * 0.5f, middle)
            val tip = arm * 0.2f
            val aside = Offset(way.y, way.x)
            val arrow = Path().apply {
                moveTo(middle + way * tip)
                lineTo(middle - way * (tip * 0.6f) + aside * tip)
                lineTo(middle - way * (tip * 0.6f) - aside * tip)
                close()
            }
            drawPath(arrow, ink)
        }
        drawPath(shape, rim, style = Stroke(1.5.dp.toPx()))
    }
}

private fun Path.moveTo(point: Offset) = moveTo(point.x, point.y)
private fun Path.lineTo(point: Offset) = lineTo(point.x, point.y)

private val arrows = mapOf(
    Button.UP to Offset(0f, -1f), Button.DOWN to Offset(0f, 1f), Button.LEFT to Offset(-1f, 0f), Button.RIGHT to Offset(1f, 0f),
)

private fun DrawScope.viewIcon() {
    val part = Size(size.width * 0.6f, size.height * 0.6f)
    val line = Stroke(1.6.dp.toPx())
    val corner = CornerRadius(2.dp.toPx())
    drawRoundRect(ink, Offset(size.width * 0.05f, size.height * 0.05f), part, corner, line)
    drawRoundRect(ink, Offset(size.width * 0.35f, size.height * 0.35f), part, corner, line)
}

private fun DrawScope.menuIcon() {
    for (y in listOf(0.22f, 0.5f, 0.78f)) {
        drawLine(ink, Offset(size.width * 0.1f, size.height * y), Offset(size.width * 0.9f, size.height * y), 2.dp.toPx(), StrokeCap.Round)
    }
}

internal fun DrawScope.keyboardIcon() {
    drawRoundRect(ink, Offset(0f, size.height * 0.2f), Size(size.width, size.height * 0.62f), CornerRadius(2.5.dp.toPx()), Stroke(1.5.dp.toPx()))
    for (y in listOf(0.38f, 0.52f)) for (x in 1..4) drawCircle(ink, 0.9.dp.toPx(), Offset(size.width * x / 5, size.height * y))
    drawLine(ink, Offset(size.width * 0.3f, size.height * 0.67f), Offset(size.width * 0.7f, size.height * 0.67f), 1.5.dp.toPx(), StrokeCap.Round)
}

internal fun DrawScope.padIcon() {
    drawRoundRect(ink, Offset(0f, size.height * 0.24f), Size(size.width, size.height * 0.54f), CornerRadius(size.height * 0.27f), Stroke(1.5.dp.toPx()))
    val middle = Offset(size.width * 0.3f, size.height * 0.51f)
    val arm = size.width * 0.11f
    drawLine(ink, middle - Offset(arm, 0f), middle + Offset(arm, 0f), 1.5.dp.toPx(), StrokeCap.Round)
    drawLine(ink, middle - Offset(0f, arm), middle + Offset(0f, arm), 1.5.dp.toPx(), StrokeCap.Round)
    drawCircle(ink, 1.3.dp.toPx(), Offset(size.width * 0.66f, size.height * 0.58f))
    drawCircle(ink, 1.3.dp.toPx(), Offset(size.width * 0.78f, size.height * 0.44f))
}
