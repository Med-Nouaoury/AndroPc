package com.andropc.app.ui

import android.app.LocaleManager
import android.os.Build
import android.os.LocaleList
import android.text.format.Formatter
import androidx.activity.compose.BackHandler
import androidx.annotation.DrawableRes
import androidx.annotation.StringRes
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextDirection
import androidx.compose.ui.unit.dp
import com.andropc.app.R
import com.andropc.app.StorageUse
import com.andropc.app.engine.Cores
import com.andropc.app.library.Game
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.Bar
import com.andropc.app.play.Controls
import com.andropc.app.play.Driver
import com.andropc.app.play.GraphicsCard
import com.andropc.app.play.Layer
import com.andropc.app.play.MovedMemory
import com.andropc.app.play.PictureShape
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.SoundDelay
import com.andropc.app.play.Shading
import com.andropc.app.play.Tiles
import com.andropc.app.play.Translation
import com.andropc.app.play.TranslationDetails
import com.andropc.app.play.Translator
import com.andropc.app.play.WindowsVersion
import com.andropc.app.play.screenMode
import com.andropc.app.play.suitedTo

/** From this width on, two things fit side by side. */
internal val WIDE = 600.dp

private enum class SettingsPage(@StringRes val title: Int, @DrawableRes val icon: Int) {
    PICTURE(R.string.set_picture, R.drawable.ic_picture),
    GRAPHICS(R.string.set_graphics, R.drawable.ic_graphics),
    MEMORY(R.string.set_memory, R.drawable.ic_memory),
    PROCESSOR(R.string.set_processor, R.drawable.ic_processor),
    SOUND(R.string.set_sound, R.drawable.ic_sound),
    CONTROLS(R.string.set_controls, R.drawable.ic_controller),
    NUMBERS(R.string.set_numbers, R.drawable.ic_numbers),
    ADVANCED(R.string.set_advanced, R.drawable.ic_advanced),
    STORAGE(R.string.set_storage, R.drawable.ic_storage),
    LANGUAGE(R.string.set_language, R.drawable.ic_language),
    ABOUT(R.string.set_about, R.drawable.ic_about);

    /** Whether a single game can have its own. */
    val forGames get() = this <= ADVANCED
}

/** The settings of the app, and those for all games. */
@Composable
fun SettingsScreen(
    options: PlayOptions, onChange: (PlayOptions) -> Unit,
    storage: StorageUse?, onCountStorage: () -> Unit, onClearShaders: () -> Unit,
) {
    val context = LocalContext.current
    val pages = SettingsPage.entries.filter { it != SettingsPage.LANGUAGE || Build.VERSION.SDK_INT >= 33 }
    Pages(
        stringResource(R.string.tab_settings), onBack = null, pages,
        summary = { page ->
            when (page) {
                SettingsPage.STORAGE -> stringResource(R.string.storage_summary)
                SettingsPage.LANGUAGE -> languageName(appLanguage())
                SettingsPage.ABOUT -> stringResource(R.string.about_version, versionName())
                else -> summary(page, options)
            }
        },
        note = stringResource(R.string.settings_note),
    ) { page ->
        when (page) {
            SettingsPage.STORAGE -> StoragePage(storage, onCountStorage, onClearShaders)
            SettingsPage.LANGUAGE -> LanguagePage { context.getSystemService(LocaleManager::class.java).applicationLocales = LocaleList.forLanguageTags(it) }
            SettingsPage.ABOUT -> AboutPage()
            else -> OptionsPage(page, options, onChange)
        }
    }
}

/** The same settings for one game, which can follow those for all games or have its own. */
@Composable
fun GameSettingsScreen(game: Game, options: PlayOptions, own: Boolean, auto: Set<AutoSetting>, onOwn: (Boolean) -> Unit, onChange: (PlayOptions) -> Unit, onBack: () -> Unit) {
    val atWork = auto.filter { it.worksWith(options) }
    Pages(
        game.title, onBack, SettingsPage.entries.filter { it.forGames },
        summary = { summary(it, options) },
        note = stringResource(R.string.settings_note),
        enabled = own,
        top = {
            Panel { SwitchRow(stringResource(R.string.own_title), stringResource(if (own) R.string.own_on else if (atWork.isEmpty()) R.string.own_off else R.string.own_off_auto), own, onOwn) }
            if (atWork.isNotEmpty()) {
                Panel(title = autoTitle(game)) {
                    // Some are steps of the same thing, or need the same words.
                    atWork.map { it.label }.distinct().forEach { Text(stringResource(it), Modifier.padding(horizontal = 18.dp, vertical = 7.dp), style = MaterialTheme.typography.bodyMedium) }
                }
            }
        },
    ) { OptionsPage(it, options, onChange, PlayOptions().suitedTo(auto)) }
}

/** A list of pages. On a wide screen the open page is beside the list, otherwise in its place. */
@Composable
private fun Pages(
    title: String,
    onBack: (() -> Unit)?,
    pages: List<SettingsPage>,
    summary: @Composable (SettingsPage) -> String,
    note: String,
    enabled: Boolean = true,
    top: (@Composable () -> Unit)? = null,
    content: @Composable ColumnScope.(SettingsPage) -> Unit,
) {
    var chosen by rememberSaveable { mutableStateOf<SettingsPage?>(null) }
    // Turned off while a page is open.
    val open = chosen.takeIf { enabled }
    BoxWithConstraints(Modifier.fillMaxSize()) {
        val wide = maxWidth >= WIDE
        if (onBack != null) BackHandler(onBack = onBack)
        BackHandler(enabled = !wide && open != null) { chosen = null }
        val list = @Composable { modifier: Modifier, selected: SettingsPage? ->
            Column(modifier.verticalScroll(rememberScrollState())) {
                PageTitle(title, onBack)
                Column(Modifier.padding(horizontal = 16.dp).padding(bottom = 24.dp), Arrangement.spacedBy(14.dp)) {
                    top?.invoke()
                    pages.groupBy { it.forGames }.values.forEach { group ->
                        Panel {
                            group.forEach { page ->
                                LinkRow(page.icon, stringResource(page.title), summary(page), page == selected, enabled) { chosen = page }
                            }
                        }
                    }
                    Text(note, Modifier.padding(horizontal = 6.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                }
            }
        }
        val page = @Composable { modifier: Modifier, shown: SettingsPage, back: (() -> Unit)? ->
            key(shown) {
                Column(modifier.verticalScroll(rememberScrollState())) {
                    PageTitle(stringResource(shown.title), back)
                    Column(Modifier.widthIn(max = 720.dp).padding(horizontal = 16.dp).padding(bottom = 24.dp), Arrangement.spacedBy(14.dp)) { content(shown) }
                }
            }
        }
        if (wide) {
            val shown = open ?: pages.first().takeIf { enabled }
            Row(Modifier.fillMaxSize(), Arrangement.Center) {
                list((if (shown == null) Modifier.width(640.dp) else Modifier.weight(0.42f)).fillMaxHeight(), shown)
                if (shown != null) page(Modifier.weight(0.58f).fillMaxHeight(), shown, null)
            }
        } else if (open != null) {
            page(Modifier.fillMaxSize(), open) { chosen = null }
        } else {
            list(Modifier.fillMaxSize(), null)
        }
    }
}

@Composable
private fun sizeName(options: PlayOptions): String {
    if (options.rows == 0) return stringResource(R.string.automatic)
    val context = LocalContext.current
    val mode = remember(options.rows, options.shape) { options.screenMode(context) }
    return stringResource(R.string.picture_size, mode.width, mode.height)
}

/** The most telling values of a page, in one line. */
@Composable
private fun summary(page: SettingsPage, options: PlayOptions): String = when (page) {
    SettingsPage.PICTURE -> facts(sizeName(options), stringResource(R.string.fps, options.speedLimit))
    SettingsPage.GRAPHICS -> listOf(filterName(options.textureFilter), options.card.label.ifEmpty { stringResource(R.string.automatic) }).distinct().let { facts(*it.toTypedArray()) }
    SettingsPage.MEMORY -> listOf(textureName(options.largestTexture), memoryName(options.pcMemory)).distinct().let { facts(*it.toTypedArray()) }
    SettingsPage.PROCESSOR -> if (options.cores == 0) stringResource(options.translation.label) else facts(stringResource(options.translation.label), coresName(options.cores))
    SettingsPage.SOUND -> "${options.volume}%"
    SettingsPage.CONTROLS -> facts(stringResource(options.controls.label), "${options.buttonSize}%")
    SettingsPage.NUMBERS -> stringResource(options.bar.label)
    SettingsPage.ADVANCED -> {
        val lines = options.extra.lines().count { it.isNotBlank() }
        if (lines == 0) stringResource(R.string.extra_none) else stringResource(R.string.extra_count, lines)
    }
    else -> ""
}

@Composable
internal fun optionsSummary(options: PlayOptions): String =
    facts(sizeName(options), stringResource(R.string.fps, options.speedLimit), stringResource(options.translation.label))

@Composable
private fun memoryName(megabytes: Int) =
    if (megabytes == 0) stringResource(R.string.automatic) else stringResource(R.string.gigabytes, megabytes / 1024)

@Composable
private fun coresName(count: Int) = if (count == 0) stringResource(R.string.cores_all) else pluralStringResource(R.plurals.cores_fastest, count, count)

@Composable
private fun textureName(side: Int) = when (side) {
    0 -> stringResource(R.string.automatic)
    PlayOptions.WHOLE_TEXTURES -> stringResource(R.string.textures_whole)
    else -> stringResource(R.string.textures_up_to, side)
}

@Composable
private fun filterName(value: Int) = when (value) {
    PlayOptions.AUTOMATIC_FILTER -> stringResource(R.string.automatic)
    0 -> stringResource(R.string.filter_game)
    else -> stringResource(R.string.filter_times, value)
}

private val Translation.label
    @StringRes get() = when (this) {
        Translation.SAFE -> R.string.translation_safe
        Translation.BALANCED -> R.string.translation_balanced
        Translation.FAST -> R.string.translation_fast
        Translation.OWN -> R.string.translation_own
    }

private val Controls.label
    @StringRes get() = when (this) {
        Controls.CONTROLLER -> R.string.controls_pad
        Controls.KEYBOARD -> R.string.controls_keyboard
        Controls.TOUCH -> R.string.controls_touch
    }

private val Bar.label
    @StringRes get() = when (this) {
        Bar.ALL -> R.string.bar_all
        Bar.SPEED -> R.string.bar_speed
        Bar.NONE -> R.string.bar_none
    }

@Composable
private fun OptionsPage(page: SettingsPage, options: PlayOptions, onChange: (PlayOptions) -> Unit, usual: PlayOptions = PlayOptions()) = when (page) {
    SettingsPage.PICTURE -> PicturePage(options, onChange)
    SettingsPage.GRAPHICS -> GraphicsPage(options, onChange)
    SettingsPage.MEMORY -> MemoryPage(options, onChange)
    SettingsPage.PROCESSOR -> ProcessorPage(options, onChange)
    SettingsPage.SOUND -> Panel {
        SliderRow(stringResource(R.string.volume), stringResource(R.string.volume_about), options.volume, 0..100) { onChange(options.copy(volume = it)) }
        SegmentRow(
            stringResource(R.string.sound_delay), stringResource(R.string.sound_delay_about),
            listOf(
                SoundDelay.SHORT to stringResource(R.string.delay_short), SoundDelay.NORMAL to stringResource(R.string.delay_normal),
                SoundDelay.LONG to stringResource(R.string.delay_long),
            ),
            options.soundDelay,
        ) { onChange(options.copy(soundDelay = it)) }
    }
    SettingsPage.CONTROLS -> Panel { ControlRows(options, onChange) }
    SettingsPage.NUMBERS -> Panel { BarRow(options, onChange) }
    SettingsPage.ADVANCED -> AdvancedPage(options, onChange, usual)
    else -> Unit
}

@Composable
private fun PicturePage(options: PlayOptions, onChange: (PlayOptions) -> Unit) = Panel {
    ChoiceRow(
        stringResource(R.string.resolution), stringResource(R.string.resolution_about),
        (listOf(0) + PlayOptions.ROWS).map { rows ->
            Option(
                rows, sizeName(options.copy(rows = rows)),
                stringResource(
                    when (rows) {
                        0 -> R.string.rows_auto
                        600 -> R.string.rows_600
                        720 -> R.string.rows_720
                        800 -> R.string.rows_800
                        900 -> R.string.rows_900
                        else -> R.string.rows_1080
                    },
                ),
            )
        },
        options.rows,
    ) { onChange(options.copy(rows = it)) }
    SwitchRow(stringResource(R.string.sharp), stringResource(R.string.sharp_about), options.sharp) { onChange(options.copy(sharp = it)) }
    SmoothRow(options, onChange)
    SegmentRow(
        stringResource(R.string.shape), stringResource(R.string.shape_about),
        listOf(PictureShape.FULL to stringResource(R.string.shape_full), PictureShape.WIDE to "16:9", PictureShape.CLASSIC to "4:3"),
        options.shape,
    ) { onChange(options.copy(shape = it)) }
    SegmentRow(
        stringResource(R.string.speed_limit), stringResource(R.string.speed_limit_about),
        PlayOptions.SPEED_LIMITS.map { it to "$it" }, options.speedLimit,
    ) { onChange(options.copy(speedLimit = it)) }
    SwitchRow(stringResource(R.string.steady), stringResource(R.string.steady_about), options.steady) { onChange(options.copy(steady = it)) }
}

@Composable
private fun GraphicsPage(options: PlayOptions, onChange: (PlayOptions) -> Unit) {
    Panel(title = stringResource(R.string.graphics_quality)) {
        ChoiceRow(
            stringResource(R.string.filter), stringResource(R.string.filter_about),
            PlayOptions.TEXTURE_FILTERS.map { Option(it, filterName(it)) }, options.textureFilter,
        ) { onChange(options.copy(textureFilter = it)) }
        SegmentRow(
            stringResource(R.string.bias), stringResource(R.string.bias_about),
            listOf(5 to stringResource(R.string.bias_soft), 0 to stringResource(R.string.bias_normal), -5 to stringResource(R.string.bias_sharp)),
            options.textureBias,
        ) { onChange(options.copy(textureBias = it)) }
    }
    Panel(title = stringResource(R.string.graphics_speed)) {
        SwitchRow(stringResource(R.string.half), stringResource(R.string.half_about), options.halfPrecision) { onChange(options.copy(halfPrecision = it)) }
        SegmentRow(
            stringResource(R.string.shading), stringResource(R.string.shading_about),
            listOf(
                Shading.FULL to stringResource(R.string.shading_full), Shading.HALF to stringResource(R.string.shading_half),
                Shading.QUARTER to stringResource(R.string.shading_quarter),
            ),
            options.shading,
        ) { onChange(options.copy(shading = it)) }
        SegmentRow(
            stringResource(R.string.tiles), stringResource(R.string.tiles_about),
            listOf(
                Tiles.AUTOMATIC to stringResource(R.string.automatic), Tiles.ALWAYS to stringResource(R.string.always),
                Tiles.NEVER to stringResource(R.string.never),
            ),
            options.tiles,
        ) { onChange(options.copy(tiles = it)) }
        SwitchRow(stringResource(R.string.reaction), stringResource(R.string.reaction_about), options.quickReaction) { onChange(options.copy(quickReaction = it)) }
        SwitchRow(stringResource(R.string.chip_times), stringResource(R.string.chip_times_about), options.chipTimes) { onChange(options.copy(chipTimes = it)) }
    }
    Panel(title = stringResource(R.string.graphics_told)) {
        ChoiceRow(
            stringResource(R.string.card), stringResource(R.string.card_about),
            GraphicsCard.entries.map { Option(it, it.label.ifEmpty { stringResource(R.string.automatic) }) }, options.card,
        ) { onChange(options.copy(card = it)) }
        ChoiceRow(
            stringResource(R.string.windows_version), stringResource(R.string.windows_version_about),
            WindowsVersion.entries.map { Option(it, it.label.ifEmpty { stringResource(R.string.automatic) }) }, options.windows,
        ) { onChange(options.copy(windows = it)) }
    }
    Panel(title = stringResource(R.string.graphics_parts)) {
        SegmentRow(
            stringResource(R.string.driver), stringResource(R.string.driver_about),
            listOf(Driver.AUTOMATIC to stringResource(R.string.automatic), Driver.OWN to "Playcrest", Driver.OLDER to stringResource(R.string.older)),
            options.driver,
        ) { onChange(options.copy(driver = it)) }
        SegmentRow(
            stringResource(R.string.layer), stringResource(R.string.layer_about),
            listOf(Layer.AUTOMATIC to stringResource(R.string.automatic), Layer.VULKAN to "DXVK", Layer.OPENGL to "WineD3D"),
            options.layer,
        ) { onChange(options.copy(layer = it)) }
        ChoiceRow(
            stringResource(R.string.shader_threads), stringResource(R.string.shader_threads_about),
            (listOf(0) + PlayOptions.SHADER_THREADS).map { Option(it, if (it == 0) stringResource(R.string.automatic) else "$it") }, options.shaderThreads,
        ) { onChange(options.copy(shaderThreads = it)) }
    }
}

/** What decides whether a heavy game fits into the phone. */
@Composable
private fun MemoryPage(options: PlayOptions, onChange: (PlayOptions) -> Unit) {
    Panel(title = stringResource(R.string.graphics_memory)) {
        ChoiceRow(
            stringResource(R.string.textures), stringResource(R.string.textures_about),
            (listOf(0) + PlayOptions.LARGEST_TEXTURES).map { Option(it, textureName(it), if (it == 0) stringResource(R.string.textures_auto) else null) },
            options.largestTexture,
        ) { onChange(options.copy(largestTexture = it)) }
        ChoiceRow(
            stringResource(R.string.video_memory), stringResource(R.string.video_memory_about),
            (listOf(0) + PlayOptions.VIDEO_MEMORY).map { Option(it, memoryName(it), if (it == 0) stringResource(R.string.video_memory_auto) else null) },
            options.videoMemory,
        ) { onChange(options.copy(videoMemory = it)) }
        SwitchRow(stringResource(R.string.at_once), stringResource(R.string.at_once_about), options.memoryAtOnce) { onChange(options.copy(memoryAtOnce = it)) }
    }
    Panel(title = stringResource(R.string.main_memory)) {
        ChoiceRow(
            stringResource(R.string.pc_memory), stringResource(R.string.pc_memory_about),
            (listOf(0) + PlayOptions.PC_MEMORY).map { Option(it, memoryName(it), if (it == 0) stringResource(R.string.pc_memory_auto) else null) },
            options.pcMemory,
        ) { onChange(options.copy(pcMemory = it)) }
        SegmentRow(
            stringResource(R.string.moved), stringResource(R.string.moved_about),
            listOf(
                MovedMemory.AUTOMATIC to stringResource(R.string.automatic), MovedMemory.STRONG to stringResource(R.string.moved_strong),
                MovedMemory.OFF to stringResource(R.string.moved_off),
            ),
            options.movedMemory,
        ) { onChange(options.copy(movedMemory = it)) }
        SwitchRow(stringResource(R.string.room), stringResource(R.string.room_about), options.makeRoom) { onChange(options.copy(makeRoom = it)) }
    }
}

@Composable
private fun ProcessorPage(options: PlayOptions, onChange: (PlayOptions) -> Unit) {
    Panel {
        ChoiceRow(
            stringResource(R.string.translation), stringResource(R.string.translation_about),
            Translation.entries.map {
                Option(
                    it, stringResource(it.label),
                    stringResource(
                        when (it) {
                            Translation.SAFE -> R.string.translation_safe_about
                            Translation.BALANCED -> R.string.translation_balanced_about
                            Translation.FAST -> R.string.translation_fast_about
                            Translation.OWN -> R.string.translation_own_about
                        },
                    ),
                )
            },
            options.translation,
        ) { onChange(options.copy(translation = it)) }
        SegmentRow(
            stringResource(R.string.translator), stringResource(R.string.translator_about),
            listOf(
                Translator.AUTOMATIC to stringResource(R.string.automatic), Translator.NEWER to stringResource(R.string.newer),
                Translator.OLDER to stringResource(R.string.older),
            ),
            options.translator,
        ) { onChange(options.copy(translator = it)) }
        ChoiceRow(
            stringResource(R.string.cores), stringResource(R.string.cores_about),
            // One core is too few for Windows and a game together. All of them is the first choice.
            (listOf(0) + (2 until Cores.speeds.size)).map { Option(it, coresName(it)) }, options.cores,
        ) { onChange(options.copy(cores = it)) }
    }
    if (options.translation != Translation.OWN) return
    val details = options.details
    fun change(changed: TranslationDetails) = onChange(options.copy(details = changed))
    Panel(title = "Box64") {
        ChoiceRow(
            stringResource(R.string.order), stringResource(R.string.order_about),
            listOf(R.string.order_0, R.string.order_1, R.string.order_2, R.string.order_3).mapIndexed { i, name -> Option(i, stringResource(name)) },
            details.memoryOrder,
        ) { change(details.copy(memoryOrder = it)) }
        ChoiceRow(
            stringResource(R.string.flags), stringResource(R.string.flags_about),
            listOf(R.string.flags_0, R.string.flags_1, R.string.flags_2).mapIndexed { i, name -> Option(i, stringResource(name)) },
            details.flags,
        ) { change(details.copy(flags = it)) }
        ChoiceRow(
            stringResource(R.string.blocks), stringResource(R.string.blocks_about),
            listOf(R.string.blocks_0, R.string.blocks_1, R.string.blocks_2, R.string.blocks_3).mapIndexed { i, name -> Option(i, stringResource(name)) },
            details.blocks,
        ) { change(details.copy(blocks = it)) }
        SwitchRow(stringResource(R.string.returns), stringResource(R.string.returns_about), details.quickReturns) { change(details.copy(quickReturns = it)) }
        SwitchRow(stringResource(R.string.rounding), stringResource(R.string.rounding_about), details.exactRounding) { change(details.copy(exactRounding = it)) }
        SwitchRow(stringResource(R.string.nan), stringResource(R.string.nan_about), details.exactNan) { change(details.copy(exactNan = it)) }
        SwitchRow(stringResource(R.string.doubles), stringResource(R.string.doubles_about), details.doublePrecision) { change(details.copy(doublePrecision = it)) }
    }
}

/** Also in the menu of a running game, where they change at once. */
@Composable
internal fun ControlRows(options: PlayOptions, onChange: (PlayOptions) -> Unit) {
    SegmentRow(
        stringResource(R.string.controls), stringResource(R.string.controls_about), Controls.entries.map { it to stringResource(it.label) }, options.controls,
    ) { onChange(options.copy(controls = it)) }
    SliderRow(stringResource(R.string.button_size), null, options.buttonSize, PlayOptions.BUTTON_SIZE) { onChange(options.copy(buttonSize = it)) }
    SliderRow(stringResource(R.string.button_opacity), null, options.buttonOpacity, PlayOptions.BUTTON_OPACITY) { onChange(options.copy(buttonOpacity = it)) }
    SliderRow(stringResource(R.string.mouse_speed), stringResource(R.string.mouse_speed_about), options.mouseSpeed, PlayOptions.MOUSE_SPEED, 25) {
        onChange(options.copy(mouseSpeed = it))
    }
    SwitchRow(stringResource(R.string.vibration), stringResource(R.string.vibration_about), options.vibration) { onChange(options.copy(vibration = it)) }
}

/** Also in the menu over a running game. */
@Composable
internal fun SmoothRow(options: PlayOptions, onChange: (PlayOptions) -> Unit) =
    SwitchRow(stringResource(R.string.smooth), stringResource(R.string.smooth_about), options.smooth) { onChange(options.copy(smooth = it)) }

@Composable
internal fun BarRow(options: PlayOptions, onChange: (PlayOptions) -> Unit) = SegmentRow(
    stringResource(R.string.bar), stringResource(R.string.bar_about), Bar.entries.map { it to stringResource(it.label) }, options.bar,
) { onChange(options.copy(bar = it)) }

@Composable
private fun AdvancedPage(options: PlayOptions, onChange: (PlayOptions) -> Unit, usual: PlayOptions) {
    var text by rememberSaveable(options.extra) { mutableStateOf(options.extra) }
    var resetting by rememberSaveable { mutableStateOf(false) }
    val wrong = PlayOptions.wrongExtra(text)
    Panel {
        Column(Modifier.padding(horizontal = 18.dp, vertical = 12.dp), Arrangement.spacedBy(10.dp)) {
            Text(stringResource(R.string.extra), style = MaterialTheme.typography.bodyLarge)
            Text(stringResource(R.string.extra_about), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            OutlinedTextField(
                text, { text = it }, Modifier.fillMaxWidth(), minLines = 3, maxLines = 8,
                textStyle = TextStyle(fontFamily = FontFamily.Monospace, textDirection = TextDirection.Ltr),
                isError = wrong.isNotEmpty(),
                supportingText = if (wrong.isEmpty()) null else ({ Text(stringResource(R.string.extra_wrong, wrong.first())) }),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii, autoCorrectEnabled = false),
            )
            SideButton(stringResource(R.string.save), Modifier.align(Alignment.End), enabled = text != options.extra && wrong.isEmpty()) {
                onChange(options.copy(extra = text))
            }
        }
    }
    SideButton(stringResource(R.string.reset), Modifier.fillMaxWidth(), color = MaterialTheme.colorScheme.error, enabled = options != usual) { resetting = true }
    if (resetting) {
        AlertDialog(
            onDismissRequest = { resetting = false },
            text = { Text(stringResource(R.string.reset_about)) },
            confirmButton = { TextButton(onClick = { resetting = false; onChange(usual) }) { Text(stringResource(R.string.reset_confirm)) } },
            dismissButton = { TextButton(onClick = { resetting = false }) { Text(stringResource(R.string.cancel)) } },
        )
    }
}

@Composable
private fun StoragePage(use: StorageUse?, onCount: () -> Unit, onClearShaders: () -> Unit) {
    val context = LocalContext.current
    LaunchedEffect(Unit) { onCount() }
    fun size(bytes: Long?) = bytes?.let { Formatter.formatShortFileSize(context, it) } ?: "…"
    Panel {
        FactRow(stringResource(R.string.storage_engine), size(use?.engine))
        FactRow(stringResource(R.string.storage_windows), size(use?.windows))
        FactRow(stringResource(R.string.storage_shaders), size(use?.shaders))
    }
    SideButton(stringResource(R.string.clear_shaders), Modifier.fillMaxWidth(), enabled = (use?.shaders ?: 0) > 0, onClick = onClearShaders)
    Note(stringResource(R.string.clear_shaders_about))
}

@Composable
private fun Note(text: String) =
    Text(text, Modifier.padding(horizontal = 6.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

/** Empty when the app follows the phone. */
@Composable
private fun appLanguage(): String =
    if (Build.VERSION.SDK_INT < 33) "" else LocalContext.current.getSystemService(LocaleManager::class.java).applicationLocales.let { if (it.isEmpty) "" else it[0].language }

/** Languages are named in themselves, so that everyone finds their own. */
@Composable
private fun languageName(language: String) = when (language) {
    "en" -> "English"
    "ar" -> "العربية"
    else -> stringResource(R.string.language_phone)
}

@Composable
private fun LanguagePage(onChoose: (String) -> Unit) = Panel {
    ChoiceRow(
        stringResource(R.string.set_language), null, listOf("", "en", "ar").map { Option(it, languageName(it)) }, appLanguage(), onChoose,
    )
}

@Composable
private fun versionName(): String {
    val context = LocalContext.current
    return remember { context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty() }
}

@Composable
private fun AboutPage() {
    Panel {
        Row(Modifier.padding(horizontal = 14.dp, vertical = 6.dp), Arrangement.spacedBy(8.dp), Alignment.CenterVertically) {
            Image(painterResource(R.drawable.ic_logo), null, Modifier.size(76.dp))
            Column {
                Text(stringResource(R.string.app_name), style = MaterialTheme.typography.headlineSmall)
                Text(stringResource(R.string.about_version, versionName()), color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        HorizontalDivider(color = MaterialTheme.colorScheme.outlineVariant)
        Text(stringResource(R.string.about_text), Modifier.padding(18.dp), style = MaterialTheme.typography.bodyMedium)
    }
    Panel(title = stringResource(R.string.about_parts)) {
        FactRow("Wine", "LGPL 2.1")
        FactRow("Box64", "MIT")
        FactRow("FEX", "MIT")
        FactRow("DXVK", "zlib")
        FactRow("VKD3D-Proton", "LGPL 2.1")
        FactRow("Mesa Turnip, Zink", "MIT")
        FactRow("Snapdragon Game Super Resolution", "BSD 3-Clause")
        FactRow("Wine Mono", "MIT, LGPL 2.1")
        FactRow("FFmpeg", "GPL 3")
        FactRow("GnuTLS", "LGPL 2.1")
        FactRow("XZ for Java", "0BSD")
    }
    Note(stringResource(R.string.about_marks))
    Spacer(Modifier.height(4.dp))
}
