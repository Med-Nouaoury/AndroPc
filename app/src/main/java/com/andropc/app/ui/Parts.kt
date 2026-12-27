package com.andropc.app.ui

import androidx.annotation.DrawableRes
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.RadioButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import kotlin.math.roundToInt

/** The line at the top of a page. */
@Composable
internal fun PageTitle(title: String, onBack: (() -> Unit)? = null, actions: @Composable RowScope.() -> Unit = {}) {
    Row(
        Modifier.fillMaxWidth().heightIn(min = 64.dp).padding(start = if (onBack == null) 20.dp else 6.dp, end = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (onBack != null) {
            IconButton(onClick = onBack) { Icon(painterResource(R.drawable.ic_back), stringResource(R.string.back)) }
        }
        Text(title, Modifier.weight(1f), style = MaterialTheme.typography.headlineSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
        actions()
    }
}

/** Things that belong together, on a surface of their own. */
@Composable
internal fun Panel(modifier: Modifier = Modifier, title: String? = null, content: @Composable ColumnScope.() -> Unit) {
    Column(modifier.fillMaxWidth()) {
        if (title != null) {
            Text(
                title,
                Modifier.padding(start = 4.dp, top = 8.dp, bottom = 8.dp),
                style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Column(
            Modifier.fillMaxWidth().clip(MaterialTheme.shapes.large).background(MaterialTheme.colorScheme.surfaceContainer)
                .border(1.dp, MaterialTheme.colorScheme.outlineVariant, MaterialTheme.shapes.large).padding(vertical = 6.dp),
            content = content,
        )
    }
}

/** The page's main action. */
@Composable
internal fun MainButton(text: String, modifier: Modifier = Modifier, @DrawableRes icon: Int? = null, enabled: Boolean = true, onClick: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    val shape = MaterialTheme.shapes.medium
    val ink = if (enabled) Brand.ink else scheme.onSurfaceVariant
    Row(
        modifier.heightIn(min = 52.dp).clip(shape)
            .then(if (enabled) Modifier.background(Brand.gradient) else Modifier.background(scheme.surfaceContainerHigh))
            .clickable(enabled = enabled, role = Role.Button, onClick = onClick).padding(horizontal = 24.dp),
        Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally), Alignment.CenterVertically,
    ) {
        if (icon != null) Icon(painterResource(icon), null, tint = ink)
        Text(text, color = ink, style = MaterialTheme.typography.titleMedium, maxLines = 1)
    }
}

/** A second action beside [MainButton]. */
@Composable
internal fun SideButton(text: String, modifier: Modifier = Modifier, @DrawableRes icon: Int? = null, color: Color = Color.Unspecified, enabled: Boolean = true, onClick: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    val shape = MaterialTheme.shapes.medium
    val ink = if (!enabled) scheme.outline else if (color == Color.Unspecified) scheme.onSurface else color
    Row(
        modifier.heightIn(min = 52.dp).clip(shape).background(scheme.surfaceContainerHigh).border(1.dp, scheme.outlineVariant, shape)
            .clickable(enabled = enabled, role = Role.Button, onClick = onClick).padding(horizontal = 18.dp),
        Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally), Alignment.CenterVertically,
    ) {
        if (icon != null) Icon(painterResource(icon), null, tint = ink)
        Text(text, color = ink, style = MaterialTheme.typography.labelLarge, maxLines = 1)
    }
}

@Composable
internal fun Tag(text: String) = Text(
    text,
    Modifier.clip(RoundedCornerShape(8.dp)).background(MaterialTheme.colorScheme.surfaceContainerHigh).padding(horizontal = 10.dp, vertical = 5.dp),
    style = MaterialTheme.typography.labelMedium,
    color = MaterialTheme.colorScheme.onSurfaceVariant,
    maxLines = 1,
)

private val rowPadding = Modifier.padding(horizontal = 18.dp, vertical = 12.dp)

@Composable
private fun RowTexts(title: String, about: String?, modifier: Modifier = Modifier) {
    Column(modifier, Arrangement.spacedBy(2.dp)) {
        Text(title, style = MaterialTheme.typography.bodyLarge, color = MaterialTheme.colorScheme.onSurface)
        if (about != null) Text(about, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/** A name and its value, side by side. */
@Composable
internal fun FactRow(label: String, value: String) {
    Row(Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 9.dp), Arrangement.spacedBy(12.dp)) {
        Text(label, Modifier.weight(0.42f), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(value, Modifier.weight(0.58f), style = MaterialTheme.typography.bodyMedium)
    }
}

/** Opens another page. */
@Composable
internal fun LinkRow(@DrawableRes icon: Int, title: String, value: String, selected: Boolean = false, enabled: Boolean = true, lines: Int = 1, onClick: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    Row(
        Modifier.fillMaxWidth().background(if (selected) scheme.secondaryContainer else Color.Transparent)
            .clickable(enabled = enabled, onClick = onClick).padding(horizontal = 16.dp, vertical = 11.dp),
        Arrangement.spacedBy(14.dp), Alignment.CenterVertically,
    ) {
        Box(Modifier.size(40.dp).clip(MaterialTheme.shapes.small).background(scheme.surfaceContainerHigh), Alignment.Center) {
            Icon(painterResource(icon), null, Modifier.size(22.dp), tint = if (enabled) scheme.primary else scheme.outline)
        }
        Column(Modifier.weight(1f)) {
            Text(title, style = MaterialTheme.typography.bodyLarge, color = if (enabled) scheme.onSurface else scheme.onSurfaceVariant)
            Text(value, style = MaterialTheme.typography.bodySmall, color = scheme.onSurfaceVariant, maxLines = lines, overflow = TextOverflow.Ellipsis)
        }
        Icon(painterResource(R.drawable.ic_next), null, Modifier.size(20.dp), tint = scheme.outline)
    }
}

@Composable
internal fun SwitchRow(title: String, about: String?, on: Boolean, onChange: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().toggleable(on, role = Role.Switch, onValueChange = onChange).then(rowPadding),
        Arrangement.spacedBy(16.dp), Alignment.CenterVertically,
    ) {
        RowTexts(title, about, Modifier.weight(1f))
        Switch(on, onCheckedChange = null)
    }
}

/** [value] changes in steps of [step]. It is stored when the finger leaves. */
@Composable
internal fun SliderRow(title: String, about: String?, value: Int, range: IntRange, step: Int = 5, onChange: (Int) -> Unit) {
    var moving by remember(value) { mutableFloatStateOf(value.toFloat()) }
    fun stepped() = ((moving / step).roundToInt() * step).coerceIn(range)
    Column(Modifier.fillMaxWidth().then(rowPadding)) {
        Row(horizontalArrangement = Arrangement.spacedBy(16.dp), verticalAlignment = Alignment.CenterVertically) {
            RowTexts(title, about, Modifier.weight(1f))
            Text("${stepped()}%", style = MaterialTheme.typography.titleMedium, color = MaterialTheme.colorScheme.primary)
        }
        Slider(moving, { moving = it }, valueRange = range.first.toFloat()..range.last.toFloat(), onValueChangeFinished = { onChange(stepped()) })
    }
}

/** One of a few short names, all in sight. */
@Composable
internal fun <T> SegmentRow(title: String, about: String?, options: List<Pair<T, String>>, chosen: T, onChoose: (T) -> Unit) {
    Column(Modifier.fillMaxWidth().then(rowPadding), Arrangement.spacedBy(10.dp)) {
        RowTexts(title, about)
        SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
            options.forEachIndexed { i, (option, name) ->
                SegmentedButton(
                    option == chosen, { onChoose(option) }, SegmentedButtonDefaults.itemShape(i, options.size), icon = {},
                    colors = SegmentedButtonDefaults.colors(
                        activeContainerColor = MaterialTheme.colorScheme.primaryContainer,
                        activeContentColor = MaterialTheme.colorScheme.onPrimaryContainer,
                        inactiveContainerColor = Color.Transparent,
                        activeBorderColor = MaterialTheme.colorScheme.outline,
                        inactiveBorderColor = MaterialTheme.colorScheme.outline,
                    ),
                ) { Text(name, maxLines = 1, overflow = TextOverflow.Ellipsis) }
            }
        }
    }
}

internal data class Option<T>(val value: T, val name: String, val about: String? = null)

/** One of many, or of some that need a word of explanation. Shows the chosen one and opens the list. */
@Composable
internal fun <T> ChoiceRow(title: String, about: String?, options: List<Option<T>>, chosen: T, onChoose: (T) -> Unit) {
    var open by rememberSaveable { mutableStateOf(false) }
    Row(
        Modifier.fillMaxWidth().clickable { open = true }.then(rowPadding),
        Arrangement.spacedBy(16.dp), Alignment.CenterVertically,
    ) {
        RowTexts(title, about, Modifier.weight(1f))
        Text(
            options.firstOrNull { it.value == chosen }?.name.orEmpty(), Modifier.widthIn(max = 150.dp), textAlign = TextAlign.End,
            style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary, maxLines = 2, overflow = TextOverflow.Ellipsis,
        )
        Icon(painterResource(R.drawable.ic_next), null, Modifier.size(18.dp), tint = MaterialTheme.colorScheme.outline)
    }
    if (!open) return
    AlertDialog(
        onDismissRequest = { open = false },
        containerColor = MaterialTheme.colorScheme.surfaceContainer,
        title = { Text(title, style = MaterialTheme.typography.titleLarge) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                options.forEach { option ->
                    Row(
                        Modifier.fillMaxWidth().clip(MaterialTheme.shapes.small)
                            .selectable(option.value == chosen, role = Role.RadioButton) { open = false; onChoose(option.value) }.padding(vertical = 10.dp),
                        Arrangement.spacedBy(12.dp), Alignment.CenterVertically,
                    ) {
                        RadioButton(option.value == chosen, onClick = null)
                        RowTexts(option.name, option.about, Modifier.weight(1f))
                    }
                }
            }
        },
        confirmButton = { TextButton(onClick = { open = false }) { Text(stringResource(R.string.cancel)) } },
    )
}

/** Joins facts into one line. Each keeps its own direction, because Arabic pages mix both. */
internal fun facts(vararg parts: String) = parts.joinToString(" · ") { "\u2068$it\u2069" }
