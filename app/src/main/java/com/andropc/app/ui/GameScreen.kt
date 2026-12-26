package com.andropc.app.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.andropc.app.R
import com.andropc.app.device.DeviceReport
import com.andropc.app.library.Game
import com.andropc.app.plan.GraphicsLayer
import com.andropc.app.plan.LaunchPlanner

/** File paths read left to right in every language, but line up with the rest of the page. */
private val pathStyle: TextStyle
    @Composable get() = TextStyle(
        textDirection = TextDirection.Ltr,
        textAlign = if (LocalLayoutDirection.current == LayoutDirection.Rtl) TextAlign.Right else TextAlign.Left,
        fontSize = 16.sp,
    )

@Composable
fun GameScreen(
    game: Game,
    device: DeviceReport?,
    busy: Boolean,
    onBack: () -> Unit,
    onChoose: (String) -> Unit,
    onRemove: () -> Unit,
) {
    var choosing by rememberSaveable { mutableStateOf(false) }
    var removing by rememberSaveable { mutableStateOf(false) }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(bottom = 24.dp)) {
        Row(Modifier.padding(4.dp), verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = onBack) {
                Icon(painterResource(R.drawable.ic_back), stringResource(R.string.back))
            }
            Text(game.title, style = MaterialTheme.typography.headlineSmall)
        }
        Column(Modifier.padding(horizontal = 20.dp)) {
            Button(onClick = {}, enabled = false, modifier = Modifier.fillMaxWidth()) {
                Text(stringResource(R.string.play))
            }
            Text(
                stringResource(R.string.engine_missing),
                Modifier.padding(top = 8.dp),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )

            SectionTitle(stringResource(R.string.section_program))
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(game.scan.executable, Modifier.weight(1f), style = pathStyle)
                if (game.scan.executables.size > 1) {
                    TextButton(onClick = { choosing = true }, enabled = !busy) {
                        Text(stringResource(R.string.choose_program))
                    }
                }
            }
            SpecRow(stringResource(R.string.label_type), stringResource(game.scan.arch.label))
            game.scan.engine?.let { SpecRow(stringResource(R.string.label_engine), it.label) }

            if (device != null) Plan(game, device)

            TextButton(onClick = { removing = true }, Modifier.padding(top = 24.dp), enabled = !busy) {
                Text(stringResource(R.string.remove), color = MaterialTheme.colorScheme.error)
            }
        }
    }

    if (choosing) {
        AlertDialog(
            onDismissRequest = { choosing = false },
            title = { Text(stringResource(R.string.choose_program_title)) },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    game.scan.executables.forEach { path ->
                        Text(
                            path,
                            Modifier
                                .fillMaxWidth()
                                .clickable {
                                    choosing = false
                                    if (path != game.scan.executable) onChoose(path)
                                }
                                .padding(vertical = 14.dp),
                            style = pathStyle,
                            color = if (path == game.scan.executable) {
                                MaterialTheme.colorScheme.primary
                            } else {
                                MaterialTheme.colorScheme.onSurface
                            },
                        )
                    }
                }
            },
            confirmButton = {
                TextButton(onClick = { choosing = false }) { Text(stringResource(R.string.cancel)) }
            },
        )
    }
    if (removing) {
        AlertDialog(
            onDismissRequest = { removing = false },
            title = { Text(stringResource(R.string.remove_title)) },
            text = { Text(stringResource(R.string.remove_body)) },
            confirmButton = {
                TextButton(onClick = onRemove) { Text(stringResource(R.string.remove_confirm)) }
            },
            dismissButton = {
                TextButton(onClick = { removing = false }) { Text(stringResource(R.string.cancel)) }
            },
        )
    }
}

@Composable
private fun Plan(game: Game, device: DeviceReport) {
    val plan = LaunchPlanner.plan(game.scan, device)
    val unknown = stringResource(R.string.unknown)
    SectionTitle(stringResource(R.string.section_plan))
    SpecRow(
        stringResource(R.string.label_cpu),
        stringResource(if (plan.translatesCpu) R.string.cpu_translated else R.string.cpu_native),
    )
    SpecRow(stringResource(R.string.label_graphics), plan.api?.label ?: unknown)
    SpecRow(
        stringResource(R.string.label_layer),
        when (plan.layer) {
            GraphicsLayer.DXVK_2 -> "DXVK 2"
            GraphicsLayer.DXVK_1 -> "DXVK 1"
            GraphicsLayer.VKD3D_PROTON -> "VKD3D-Proton"
            GraphicsLayer.WINED3D -> stringResource(R.string.layer_wined3d)
            GraphicsLayer.OPENGL -> stringResource(R.string.layer_opengl)
            GraphicsLayer.NATIVE_VULKAN -> stringResource(R.string.layer_vulkan)
            null -> unknown
        },
    )
    if (plan.warnings.isNotEmpty()) {
        SectionTitle(stringResource(R.string.section_warnings))
        plan.warnings.forEach { Text(stringResource(it.label), Modifier.padding(vertical = 6.dp)) }
    }
}
