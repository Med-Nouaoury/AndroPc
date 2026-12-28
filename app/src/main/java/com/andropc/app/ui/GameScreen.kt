package com.andropc.app.ui

import android.content.Intent
import android.net.Uri
import android.os.Environment
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.StringRes
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import com.andropc.app.device.DeviceReport
import com.andropc.app.library.Cover
import com.andropc.app.library.Game
import com.andropc.app.library.pathOf
import com.andropc.app.plan.GraphicsLayer
import com.andropc.app.plan.LaunchPlan
import com.andropc.app.plan.LaunchPlanner
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.PlayActivity
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Played
import com.andropc.app.play.SessionReport
import java.io.File

/** File paths read left to right in every language, but line up with the rest of the page. */
@Composable
private fun TextStyle.forPath() = copy(
    textDirection = TextDirection.Ltr,
    textAlign = if (LocalLayoutDirection.current == LayoutDirection.Rtl) TextAlign.Right else TextAlign.Left,
)

class GameActions(
    val onBack: () -> Unit,
    val onSettings: () -> Unit,
    val onChoose: (String) -> Unit,
    val onRename: (String) -> Unit,
    val onPicture: (Uri) -> Unit,
    val onNoPicture: () -> Unit,
    val onRemove: () -> Unit,
)

private enum class GameDialog { PROGRAM, RENAME, REMOVE }

@Composable
fun GameScreen(
    game: Game, cover: Cover?, played: Played?, options: PlayOptions, ownOptions: Boolean, auto: Set<AutoSetting>,
    device: DeviceReport?, busy: Boolean, actions: GameActions,
) {
    var dialog by rememberSaveable { mutableStateOf<GameDialog?>(null) }
    val plan = remember(game.scan, device) { device?.let { LaunchPlanner.plan(game.scan, it) } }
    val play = rememberPlay(device)
    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth >= WIDE) {
            Row(Modifier.fillMaxSize().padding(horizontal = 16.dp), Arrangement.spacedBy(16.dp)) {
                Box(Modifier.weight(0.44f).fillMaxHeight().padding(vertical = 12.dp).clip(MaterialTheme.shapes.extraLarge)) {
                    Art(game, cover, plan, busy, actions, { dialog = it }, Modifier.fillMaxSize())
                }
                Column(Modifier.weight(0.56f).verticalScroll(rememberScrollState()).padding(vertical = 12.dp), Arrangement.spacedBy(14.dp)) {
                    Details(game, played, options, ownOptions, auto, plan, busy, { play(game) }, actions) { dialog = GameDialog.PROGRAM }
                }
            }
        } else {
            Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
                Art(game, cover, plan, busy, actions, { dialog = it }, Modifier.fillMaxWidth().height(300.dp))
                Column(Modifier.padding(horizontal = 16.dp).padding(top = 4.dp, bottom = 24.dp), Arrangement.spacedBy(14.dp)) {
                    Details(game, played, options, ownOptions, auto, plan, busy, { play(game) }, actions) { dialog = GameDialog.PROGRAM }
                }
            }
        }
    }
    when (dialog) {
        GameDialog.PROGRAM -> ProgramDialog(game, { dialog = null }, actions.onChoose)
        GameDialog.RENAME -> RenameDialog(game, { dialog = null }, actions.onRename)
        GameDialog.REMOVE -> AlertDialog(
            onDismissRequest = { dialog = null },
            title = { Text(stringResource(R.string.remove_title)) },
            text = { Text(stringResource(if (game.isInstalled) R.string.remove_installed_body else R.string.remove_body)) },
            confirmButton = {
                TextButton(onClick = actions.onRemove) { Text(stringResource(R.string.remove_confirm), color = MaterialTheme.colorScheme.error) }
            },
            dismissButton = { TextButton(onClick = { dialog = null }) { Text(stringResource(R.string.cancel)) } },
        )
        null -> Unit
    }
}

/** The game's picture with its name, and what can be changed about it. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Art(
    game: Game, cover: Cover?, plan: LaunchPlan?, busy: Boolean, actions: GameActions, onDialog: (GameDialog) -> Unit, modifier: Modifier,
) = Box(modifier) {
    GameArt(cover, game.title, Modifier.fillMaxSize(), 112.dp)
    Box(Modifier.fillMaxSize().background(Brush.verticalGradient(0.35f to Color.Transparent, 1f to MaterialTheme.colorScheme.background)))
    Row(Modifier.fillMaxWidth().padding(8.dp), Arrangement.SpaceBetween) {
        RoundButton(R.drawable.ic_back, stringResource(R.string.back), onClick = actions.onBack)
        Box {
            var open by remember { mutableStateOf(false) }
            val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { if (it != null) actions.onPicture(it) }
            RoundButton(R.drawable.ic_more, stringResource(R.string.more), enabled = !busy) { open = true }
            DropdownMenu(open, { open = false }, containerColor = MaterialTheme.colorScheme.surfaceContainerHigh, shape = MaterialTheme.shapes.medium) {
                @Composable
                fun Item(text: Int, color: Color = Color.Unspecified, onClick: () -> Unit) =
                    DropdownMenuItem({ Text(stringResource(text), color = color) }, { open = false; onClick() })
                Item(R.string.choose_picture) { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }
                if (cover?.picture != null) Item(R.string.remove_picture, onClick = actions.onNoPicture)
                Item(R.string.rename) { onDialog(GameDialog.RENAME) }
                Item(R.string.remove, MaterialTheme.colorScheme.error) { onDialog(GameDialog.REMOVE) }
            }
        }
    }
    Column(Modifier.align(Alignment.BottomStart).padding(horizontal = 20.dp, vertical = 16.dp), Arrangement.spacedBy(10.dp)) {
        Text(game.title, style = MaterialTheme.typography.headlineMedium, maxLines = 2, overflow = TextOverflow.Ellipsis)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Tag(stringResource(game.scan.arch.label))
            plan?.api?.let { Tag(it.label) }
            game.scan.engine?.let { Tag(it.label) }
        }
    }
}

@Composable
private fun RoundButton(icon: Int, name: String, enabled: Boolean = true, onClick: () -> Unit) =
    IconButton(onClick, Modifier.clip(CircleShape).background(Color(0x8C0A0E18)), enabled) { Icon(painterResource(icon), name, tint = Color.White) }

@Composable
private fun Details(
    game: Game, played: Played?, options: PlayOptions, ownOptions: Boolean, auto: Set<AutoSetting>, plan: LaunchPlan?, busy: Boolean,
    onPlay: () -> Unit, actions: GameActions, onProgram: () -> Unit,
) {
    MainButton(stringResource(R.string.play), Modifier.fillMaxWidth(), R.drawable.ic_play, plan?.canStart == true, onPlay)
    if (plan?.canStart == false) {
        Text(
            stringResource(R.string.cannot_start), Modifier.padding(horizontal = 6.dp),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        Fact(stringResource(R.string.stat_time), played?.let { duration(it.seconds) } ?: "–", Modifier.weight(1f))
        Fact(stringResource(R.string.stat_speed), played?.pictures?.let { stringResource(R.string.fps, it) } ?: "–", Modifier.weight(1f))
        Fact(stringResource(R.string.stat_last), if (played == null) "–" else lastPlayed(played), Modifier.weight(1f))
    }
    val source = when {
        ownOptions -> stringResource(R.string.own_short)
        auto.none { it.worksWith(options) } -> stringResource(R.string.general_short)
        else -> autoTitle(game)
    }
    Panel {
        LinkRow(
            R.drawable.ic_settings, stringResource(R.string.game_settings),
            "$source · ${optionsSummary(options)}", onClick = actions.onSettings,
        )
        val context = LocalContext.current
        if (remember(game.id, played) { SessionReport.exists(context, game.id) }) {
            LinkRow(R.drawable.ic_share, stringResource(R.string.share_last), stringResource(R.string.share_last_about)) {
                SessionReport.share(context, game.id, game.title)
            }
        }
    }
    if (!plan?.warnings.isNullOrEmpty()) {
        Panel(title = stringResource(R.string.section_warnings)) {
            plan!!.warnings.forEach {
                Row(Modifier.padding(horizontal = 16.dp, vertical = 9.dp), Arrangement.spacedBy(12.dp)) {
                    Icon(painterResource(R.drawable.ic_warning), null, Modifier.size(20.dp), tint = Brand.fair)
                    Text(stringResource(it.label), style = MaterialTheme.typography.bodyMedium)
                }
            }
        }
    }
    Panel(title = stringResource(R.string.section_program)) {
        val several = game.scan.executables.size > 1
        Row(
            Modifier.fillMaxWidth().clickable(enabled = several && !busy, onClick = onProgram).padding(horizontal = 18.dp, vertical = 12.dp),
            Arrangement.spacedBy(12.dp), Alignment.CenterVertically,
        ) {
            Text(game.scan.executable, Modifier.weight(1f), style = MaterialTheme.typography.bodyLarge.forPath())
            if (several) Text(stringResource(R.string.choose_program), style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary)
        }
        if (plan != null) {
            FactRow(stringResource(R.string.label_cpu), stringResource(if (plan.translatesCpu) R.string.cpu_translated else R.string.cpu_native))
            FactRow(stringResource(R.string.label_layer), layerName(plan.layer))
        }
    }
}

@Composable
internal fun Fact(label: String, value: String, modifier: Modifier = Modifier) {
    val scheme = MaterialTheme.colorScheme
    Column(
        modifier.clip(MaterialTheme.shapes.medium).background(scheme.surfaceContainer).border(1.dp, scheme.outlineVariant, MaterialTheme.shapes.medium)
            .padding(horizontal = 12.dp, vertical = 12.dp),
        Arrangement.spacedBy(3.dp),
    ) {
        Text(value, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
        Text(label, style = MaterialTheme.typography.labelSmall, color = scheme.onSurfaceVariant, maxLines = 1, overflow = TextOverflow.Ellipsis)
    }
}

@Composable
private fun layerName(layer: GraphicsLayer?) = when (layer) {
    GraphicsLayer.DXVK_2 -> "DXVK 2"
    GraphicsLayer.DXVK_1 -> "DXVK 1"
    GraphicsLayer.VKD3D_PROTON -> "VKD3D-Proton"
    GraphicsLayer.WINED3D -> stringResource(R.string.layer_wined3d)
    GraphicsLayer.OPENGL -> stringResource(R.string.layer_opengl)
    GraphicsLayer.NATIVE_VULKAN -> stringResource(R.string.layer_vulkan)
    null -> stringResource(R.string.unknown)
}

@Composable
private fun ProgramDialog(game: Game, onClose: () -> Unit, onChoose: (String) -> Unit) = AlertDialog(
    onDismissRequest = onClose,
    title = { Text(stringResource(R.string.choose_program_title)) },
    text = {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            game.scan.executables.forEach { path ->
                val chosen = path == game.scan.executable
                Text(
                    path,
                    Modifier.fillMaxWidth().clip(MaterialTheme.shapes.small).clickable {
                        onClose()
                        if (!chosen) onChoose(path)
                    }.padding(vertical = 14.dp),
                    style = MaterialTheme.typography.bodyLarge.forPath(),
                    color = if (chosen) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface,
                )
            }
        }
    },
    confirmButton = { TextButton(onClick = onClose) { Text(stringResource(R.string.cancel)) } },
)

@Composable
private fun RenameDialog(game: Game, onClose: () -> Unit, onRename: (String) -> Unit) {
    var name by rememberSaveable { mutableStateOf(game.title) }
    AlertDialog(
        onDismissRequest = onClose,
        title = { Text(stringResource(R.string.rename)) },
        text = { OutlinedTextField(name, { name = it }, singleLine = true) },
        confirmButton = {
            TextButton(onClick = { onClose(); onRename(name) }, enabled = name.isNotBlank()) { Text(stringResource(R.string.save)) }
        },
        dismissButton = { TextButton(onClick = onClose) { Text(stringResource(R.string.cancel)) } },
    )
}

/** Starts a game, or says what is missing for it. */
@Composable
internal fun rememberPlay(device: DeviceReport?): (Game) -> Unit {
    val context = LocalContext.current
    var problem by rememberSaveable { mutableStateOf<Int?>(null) }
    problem?.let { ProblemDialog(it) { problem = null } }
    return { game ->
        val folder = pathOf(game.folderUri)
        problem = when {
            folder == null -> R.string.play_no_path
            !game.isInstalled && !Environment.isExternalStorageManager() -> R.string.play_permission
            !File(folder, game.scan.executable).isFile -> R.string.error_folder
            else -> null
        }
        if (problem == null) context.startActivity(PlayActivity.forGame(context, folder!!, game, AutoSetting.of(game.scan, device?.gpu)))
    }
}

/** Says why something cannot start, and leads to Android's settings when the permission is missing. */
@Composable
internal fun ProblemDialog(@StringRes text: Int, onClose: () -> Unit) {
    val context = LocalContext.current
    val asks = text == R.string.play_permission || text == R.string.setup_permission
    AlertDialog(
        onDismissRequest = onClose,
        text = { Text(stringResource(text)) },
        confirmButton = {
            TextButton(onClick = {
                onClose()
                if (asks) {
                    context.startActivity(
                        Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:${context.packageName}")),
                    )
                }
            }) { Text(stringResource(if (asks) R.string.open_settings else R.string.close)) }
        },
        dismissButton = {
            if (asks) TextButton(onClick = onClose) { Text(stringResource(R.string.cancel)) }
        },
    )
}
