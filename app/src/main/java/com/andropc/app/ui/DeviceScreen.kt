package com.andropc.app.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.text.format.Formatter
import androidx.annotation.StringRes
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import com.andropc.app.device.DeviceReport
import com.andropc.app.device.DeviceVerdict
import com.andropc.app.engine.EngineTest

@Composable
fun DeviceScreen(
    device: DeviceReport?,
    engineTest: EngineTest?,
    onTestEngine: () -> Unit,
    windowsTest: EngineTest?,
    onTestWindows: () -> Unit,
    onTestGraphics: () -> Unit,
) {
    if (device == null) return
    val context = LocalContext.current
    val scheme = MaterialTheme.colorScheme
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(20.dp)) {
        Text(
            stringResource(device.verdict.label),
            style = MaterialTheme.typography.headlineSmall,
            color = if (device.verdict == DeviceVerdict.UNSUPPORTED) scheme.error else scheme.primary,
        )
        Text(
            stringResource(R.string.verdict_note),
            Modifier.padding(top = 4.dp, bottom = 12.dp),
            style = MaterialTheme.typography.bodySmall,
            color = scheme.onSurfaceVariant,
        )
        device.problems.forEach { Text(stringResource(it.label), Modifier.padding(vertical = 6.dp)) }
        HorizontalDivider(Modifier.padding(vertical = 12.dp), color = scheme.surfaceContainerHigh)

        SpecRow(stringResource(R.string.spec_model), device.model)
        device.chip?.let { SpecRow(stringResource(R.string.spec_chip), it) }
        SpecRow(stringResource(R.string.spec_android), device.androidVersion)
        SpecRow(
            stringResource(R.string.spec_ram),
            Formatter.formatShortFileSize(context, device.totalRamBytes),
        )
        SpecRow(
            stringResource(R.string.spec_storage),
            Formatter.formatShortFileSize(context, device.freeStorageBytes),
        )
        device.gpu?.let { gpu ->
            SpecRow(stringResource(R.string.spec_gpu), gpu.name)
            SpecRow(stringResource(R.string.spec_vulkan), "${gpu.apiMajor}.${gpu.apiMinor}")
            gpu.driver?.let { SpecRow(stringResource(R.string.spec_driver), it) }
        }
        TestSection(
            engineTest, onTestEngine,
            R.string.engine_title, R.string.engine_intro, R.string.engine_test, R.string.engine_passed,
        )
        TestSection(
            windowsTest, onTestWindows,
            R.string.windows_title, R.string.windows_intro, R.string.windows_test, R.string.windows_passed,
        )
        SectionTitle(stringResource(R.string.graphics_title))
        Text(stringResource(R.string.graphics_intro), Modifier.padding(vertical = 6.dp))
        // The tests share one Windows folder, so they run one at a time.
        Button(onClick = onTestGraphics, enabled = windowsTest?.inProgress != true) {
            Text(stringResource(R.string.graphics_test))
        }
    }
}

/** A button that runs one of the engine's own checks, with its result. */
@Composable
private fun TestSection(
    test: EngineTest?,
    onTest: () -> Unit,
    @StringRes title: Int,
    @StringRes intro: Int,
    @StringRes button: Int,
    @StringRes passed: Int,
) {
    val clipboard = LocalContext.current.getSystemService(ClipboardManager::class.java)
    SectionTitle(stringResource(title))
    Text(
        when (test) {
            null -> stringResource(intro)
            EngineTest.Running -> stringResource(R.string.engine_running)
            is EngineTest.Installing -> stringResource(R.string.engine_installing, test.percent)
            EngineTest.NotOnThisCpu -> stringResource(R.string.engine_wrong_cpu)
            is EngineTest.Passed -> stringResource(passed, test.milliseconds)
            is EngineTest.Failed -> stringResource(R.string.engine_failed)
        },
        Modifier.padding(vertical = 6.dp),
        color = if (test is EngineTest.Failed) MaterialTheme.colorScheme.error else Color.Unspecified,
    )
    if (test?.inProgress == true) KeepScreenOn()
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(onClick = onTest, enabled = test?.inProgress != true) {
            Text(stringResource(button))
        }
        val log = when (test) {
            is EngineTest.Passed -> test.log
            is EngineTest.Failed -> test.log
            else -> null
        }
        if (log != null) {
            TextButton(onClick = { clipboard.setPrimaryClip(ClipData.newPlainText("Playcrest", log)) }) {
                Text(stringResource(R.string.engine_copy_log))
            }
        }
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
