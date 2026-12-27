package com.andropc.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.text.format.Formatter
import androidx.annotation.DrawableRes
import androidx.annotation.StringRes
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import com.andropc.app.device.DeviceReport
import com.andropc.app.device.DeviceVerdict
import com.andropc.app.engine.EngineTest
import com.andropc.app.plan.GameKind
import com.andropc.app.plan.NeedsReport

@Composable
fun DeviceScreen(
    device: DeviceReport?,
    engineTest: EngineTest?,
    onTestEngine: () -> Unit,
    windowsTest: EngineTest?,
    onTestWindows: () -> Unit,
    needs: NeedsReport?,
    onCheckNeeds: () -> Unit,
    onMeasure: () -> Unit,
) = Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
    PageTitle(stringResource(R.string.tab_device))
    if (device == null) return@Column
    Column(Modifier.widthIn(max = 760.dp).padding(horizontal = 16.dp).padding(bottom = 24.dp), Arrangement.spacedBy(14.dp)) {
        Verdict(device)
        Specs(device)
        Kinds(needs, enabled = windowsTest?.inProgress != true, onCheckNeeds)
        Panel(title = stringResource(R.string.tests)) {
            TestRow(
                engineTest, onTestEngine, R.drawable.ic_processor,
                R.string.engine_title, R.string.engine_intro, R.string.engine_test, R.string.engine_passed,
            )
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            TestRow(
                windowsTest, onTestWindows, R.drawable.ic_library,
                R.string.windows_title, R.string.windows_intro, R.string.windows_test, R.string.windows_passed,
            )
            HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
            Test(R.drawable.ic_numbers, stringResource(R.string.speed_title), stringResource(R.string.speed_intro)) {
                SideButton(stringResource(R.string.speed_test), enabled = windowsTest?.inProgress != true, onClick = onMeasure)
            }
        }
    }
}

@Composable
private fun Verdict(device: DeviceReport) = Panel {
    val color = when (device.verdict) {
        DeviceVerdict.GOOD -> Brand.good
        DeviceVerdict.LIMITED -> Brand.fair
        DeviceVerdict.UNSUPPORTED -> MaterialTheme.colorScheme.error
    }
    Row(Modifier.padding(horizontal = 18.dp, vertical = 12.dp), Arrangement.spacedBy(14.dp), Alignment.CenterVertically) {
        Box(Modifier.size(46.dp).clip(CircleShape).background(color.copy(alpha = 0.16f)), Alignment.Center) {
            Icon(painterResource(if (device.verdict == DeviceVerdict.GOOD) R.drawable.ic_check else R.drawable.ic_warning), null, tint = color)
        }
        Column(Modifier.weight(1f)) {
            Text(stringResource(device.verdict.label), style = MaterialTheme.typography.titleLarge)
            Text(stringResource(R.string.verdict_note), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
    device.problems.forEach {
        Text(stringResource(it.label), Modifier.padding(horizontal = 18.dp, vertical = 6.dp), style = MaterialTheme.typography.bodyMedium)
    }
}

@Composable
private fun Specs(device: DeviceReport) = Panel(title = stringResource(R.string.specs)) {
    val context = LocalContext.current
    FactRow(stringResource(R.string.spec_model), device.model)
    device.chip?.let { FactRow(stringResource(R.string.spec_chip), it) }
    device.gpu?.let { FactRow(stringResource(R.string.spec_gpu), it.name) }
    FactRow(stringResource(R.string.spec_ram), Formatter.formatShortFileSize(context, device.totalRamBytes))
    FactRow(stringResource(R.string.spec_storage), Formatter.formatShortFileSize(context, device.freeStorageBytes))
    FactRow(stringResource(R.string.spec_android), device.androidVersion)
    device.gpu?.let { gpu ->
        FactRow(stringResource(R.string.spec_vulkan), "${gpu.apiMajor}.${gpu.apiMinor}")
        gpu.driver?.let { FactRow(stringResource(R.string.spec_driver), it) }
    }
}

/** The kinds of PC games, and what each still lacks on this phone. The checks share one Windows folder, so they run one at a time. */
@Composable
private fun Kinds(needs: NeedsReport?, enabled: Boolean, onCheck: () -> Unit) = Panel(title = stringResource(R.string.kinds)) {
    Test(R.drawable.ic_controller, stringResource(R.string.needs_title), stringResource(R.string.needs_intro)) {
        SideButton(stringResource(R.string.needs_test), enabled = enabled, onClick = onCheck)
    }
    if (needs == null) return@Panel
    val comma = stringResource(R.string.comma)
    GameKind.entries.forEach { kind ->
        val missing = needs.missing(kind).map { it.text() }
        val color = if (missing.isEmpty()) Brand.good else Brand.fair
        HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
        Row(Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 12.dp), Arrangement.spacedBy(14.dp), Alignment.CenterVertically) {
            Icon(painterResource(if (missing.isEmpty()) R.drawable.ic_check else R.drawable.ic_warning), null, Modifier.size(24.dp), tint = color)
            Column(Modifier.weight(1f)) {
                Text(stringResource(kind.label), style = MaterialTheme.typography.titleSmall)
                Text(
                    if (missing.isEmpty()) stringResource(R.string.kind_ready) else stringResource(R.string.kind_missing, missing.joinToString(comma)),
                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
    }
}

/** One of the engine's own checks, with its result. */
@Composable
private fun TestRow(
    test: EngineTest?,
    onTest: () -> Unit,
    @DrawableRes icon: Int,
    @StringRes title: Int,
    @StringRes intro: Int,
    @StringRes button: Int,
    @StringRes passed: Int,
) {
    val clipboard = LocalContext.current.getSystemService(ClipboardManager::class.java)
    val text = when (test) {
        null -> stringResource(intro)
        EngineTest.Running -> stringResource(R.string.engine_running)
        is EngineTest.Installing -> stringResource(R.string.engine_installing, test.percent)
        EngineTest.NotOnThisCpu -> stringResource(R.string.engine_wrong_cpu)
        is EngineTest.Passed -> stringResource(passed, test.milliseconds)
        is EngineTest.Failed -> stringResource(R.string.engine_failed)
    }
    val color = when (test) {
        is EngineTest.Passed -> Brand.good
        is EngineTest.Failed -> MaterialTheme.colorScheme.error
        else -> MaterialTheme.colorScheme.onSurfaceVariant
    }
    if (test?.inProgress == true) KeepScreenOn()
    Test(icon, stringResource(title), text, color) {
        SideButton(stringResource(button), enabled = test?.inProgress != true, onClick = onTest)
        val log = when (test) {
            is EngineTest.Passed -> test.log
            is EngineTest.Failed -> test.log
            else -> null
        }
        if (log != null) {
            SideButton(stringResource(R.string.engine_copy_log)) { clipboard.setPrimaryClip(ClipData.newPlainText("Playcrest", log)) }
        }
    }
}

@Composable
private fun Test(
    @DrawableRes icon: Int, title: String, text: String, color: Color = MaterialTheme.colorScheme.onSurfaceVariant, buttons: @Composable () -> Unit,
) = Row(Modifier.fillMaxWidth().padding(horizontal = 18.dp, vertical = 14.dp), Arrangement.spacedBy(14.dp)) {
    Icon(painterResource(icon), null, Modifier.size(24.dp), tint = MaterialTheme.colorScheme.primary)
    Column(Modifier.weight(1f)) {
        Text(title, style = MaterialTheme.typography.titleMedium)
        Text(text, Modifier.padding(top = 2.dp, bottom = 12.dp), style = MaterialTheme.typography.bodyMedium, color = color)
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) { buttons() }
    }
}

@Composable
private fun KeepScreenOn() {
    val view = LocalView.current
    DisposableEffect(view) {
        view.keepScreenOn = true
        onDispose { view.keepScreenOn = false }
    }
}
