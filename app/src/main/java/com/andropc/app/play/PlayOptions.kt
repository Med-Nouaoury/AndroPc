package com.andropc.app.play

import com.andropc.app.engine.ScreenMode
import org.json.JSONException
import org.json.JSONObject

/** The shape of the Windows screen. Where it does not fill the phone, the sides stay black. */
enum class PictureShape { FULL, WIDE, CLASSIC }

/** Whether the graphics chip finishes a picture square by square. [drawing] is Turnip's name for it, null for its own choice. */
enum class Tiles(val drawing: String?) { AUTOMATIC(null), ALWAYS("prefer_gmem"), NEVER("prefer_sysmem") }

/** How many [pixels] of solid things share one color, which saves the graphics chip work. See lighter_shading.h. */
enum class Shading(val pixels: String?) { FULL(null), HALF("2x1"), QUARTER("2x2") }

/** The graphics card that games are told about. Some choose their settings by its name. */
enum class GraphicsCard(val vendor: String, val device: String, val label: String) {
    AUTOMATIC("", "", ""),
    NVIDIA("10de", "1c03", "NVIDIA GeForce GTX 1060 6GB"),
    AMD("1002", "67df", "AMD Radeon RX 580"),
}

/** How PC code is turned into ARM code: from the most exact to the fastest. */
enum class Translation { SAFE, BALANCED, FAST, OWN }

/** Which of the two translators for 64-bit programs. [AUTOMATIC]: the newer one, unless its test or a game has failed with it. */
enum class Translator { AUTOMATIC, NEWER, OLDER }

/** Which graphics driver. [OWN] is the app's, which needs less memory, also for a game that crashed with it. [OLDER] is the ready-made one. */
enum class Driver { AUTOMATIC, OWN, OLDER }

/** What draws for DirectX 8 to 11. [OPENGL] is Wine's own, slower, for games that the other one does not draw right. */
enum class Layer { AUTOMATIC, VULKAN, OPENGL }

/** Whether memory that a game does not use goes into a file on the phone, see engine/aside.h. [way] is how that is told what to do. */
enum class MovedMemory(val way: String) { AUTOMATIC(""), STRONG("strong"), OFF("off") }

/** What games are told about Windows. [key] is Wine's name for it, null for its usual one. */
enum class WindowsVersion(val key: String?, val label: String) {
    AUTOMATIC(null, ""),
    WINDOWS_11("win11", "Windows 11"),
    WINDOWS_10("win10", "Windows 10"),
    WINDOWS_8("win81", "Windows 8.1"),
    WINDOWS_7("win7", "Windows 7"),
    WINDOWS_XP("winxp64", "Windows XP"),
}

/** Box64's own switches, for [Translation.OWN]. FEX, which translates 64-bit programs, has fewer and gets the nearest ones. */
data class TranslationDetails(
    val memoryOrder: Int = 0,
    val flags: Int = 1,
    val blocks: Int = 2,
    val quickReturns: Boolean = true,
    val exactRounding: Boolean = false,
    val exactNan: Boolean = false,
    val doublePrecision: Boolean = false,
) {
    fun environment() = mapOf(
        "BOX64_DYNAREC_STRONGMEM" to "$memoryOrder",
        "BOX64_DYNAREC_SAFEFLAGS" to "$flags",
        "BOX64_DYNAREC_BIGBLOCK" to "$blocks",
        "BOX64_DYNAREC_CALLRET" to if (quickReturns) "1" else "0",
        "BOX64_DYNAREC_FASTROUND" to if (exactRounding) "0" else "1",
        "BOX64_DYNAREC_FASTNAN" to if (exactNan) "0" else "1",
        "BOX64_DYNAREC_X87DOUBLE" to if (doublePrecision) "1" else "0",
        // PC programs count on threads seeing each other's writes in order. FEX can promise that at a low price
        // for plain values, so only the fastest choice gives it up. Games rarely need it for large ones and for copies.
        "FEX_TSOENABLED" to if (memoryOrder > 0 || flags > 0) "1" else "0",
        "FEX_VECTORTSOENABLED" to if (memoryOrder > 1) "1" else "0",
        "FEX_MEMCPYSETTSOENABLED" to if (memoryOrder > 1) "1" else "0",
        "FEX_MULTIBLOCK" to if (blocks > 0) "1" else "0",
        "FEX_X87REDUCEDPRECISION" to if (exactRounding) "0" else "1",
    )
}

/** How much sound is prepared ahead, in thousandths of a second. More survives a busy processor, but comes later. */
enum class SoundDelay(val milliseconds: Int) { SHORT(10), NORMAL(20), LONG(60) }

/** What is on the screen while playing. With [TOUCH] a tap clicks where the finger is. */
enum class Controls { CONTROLLER, KEYBOARD, TOUCH }

enum class Bar { ALL, SPEED, NONE }

/** Everything a player can set for games. The defaults are what worked best on a Galaxy S24 Ultra. */
data class PlayOptions(
    /** How many rows of pixels games draw. The picture is stretched to the screen. 0 leaves it to the app: see [rowsWith]. */
    val rows: Int = 0,
    /** Stretch the picture with clear edges, which costs the graphics chip a little. */
    val sharp: Boolean = false,
    val shape: PictureShape = PictureShape.FULL,
    /** The most pictures per second. A light scene that ran faster would only heat the phone for the next heavy one. */
    val speedLimit: Int = 60,
    /** Let the app hold a heavy game at [GOOD] or [STEADY] pictures per second, or shade it less finely, while it runs. See [Conductor]. */
    val steady: Boolean = true,
    /** Show one more picture between every two of the game, made by the app, while the screen has time for them. */
    val smooth: Boolean = true,

    /** 0 leaves it to the game, and [AUTOMATIC_FILTER] to the app. */
    val textureFilter: Int = AUTOMATIC_FILTER,
    /** In tenths, below 0 for sharper textures. */
    val textureBias: Int = 0,
    val halfPrecision: Boolean = false,
    val tiles: Tiles = Tiles.AUTOMATIC,
    val shading: Shading = Shading.FULL,
    val quickReaction: Boolean = false,
    val card: GraphicsCard = GraphicsCard.AUTOMATIC,
    /** What games are told, in megabytes. 0 leaves it to the app: see [videoMemoryOn]. */
    val videoMemory: Int = 0,

    /** The longest side that textures may have, in pixels. 0 leaves it to the app, and [WHOLE_TEXTURES] is no limit. */
    val largestTexture: Int = 0,
    /** How much memory Windows tells games of, in megabytes. 0 leaves it to the app: see [toldMemory]. */
    val pcMemory: Int = 0,
    val movedMemory: MovedMemory = MovedMemory.AUTOMATIC,
    /** Games get all graphics memory that they ask for at once, and not only when they use it, see engine/later.h. */
    val memoryAtOnce: Boolean = false,
    /** Before a heavy game starts, Android has to pack or close what other apps have left in the memory, see [RoomService]. */
    val makeRoom: Boolean = true,
    /** The report then says what the graphics chip spends its time with, see [ChipTimes]. */
    val chipTimes: Boolean = false,

    val driver: Driver = Driver.AUTOMATIC,
    val layer: Layer = Layer.AUTOMATIC,
    /** How many threads prepare shaders for DirectX 8 to 11. 0 leaves it to the app. */
    val shaderThreads: Int = 0,
    val windows: WindowsVersion = WindowsVersion.AUTOMATIC,

    val translation: Translation = Translation.BALANCED,
    val details: TranslationDetails = TranslationDetails(),
    val translator: Translator = Translator.AUTOMATIC,
    /** How many of the phone's cores games may use, the fastest ones first. 0 is all of them. */
    val cores: Int = 0,

    /** In percent. */
    val volume: Int = 100,
    val soundDelay: SoundDelay = SoundDelay.NORMAL,

    val controls: Controls = Controls.CONTROLLER,
    /** In percent, as the two after it. */
    val buttonSize: Int = 100,
    val buttonOpacity: Int = 100,
    val mouseSpeed: Int = 100,
    val vibration: Boolean = true,

    val bar: Bar = Bar.ALL,

    /** Lines like NAME=value, for Wine, Box64, FEX, DXVK and VKD3D-Proton. */
    val extra: String = "",
) {
    /** [auto] only matters while the player has not chosen a size. */
    fun rowsWith(auto: Set<AutoSetting>): Int {
        if (rows > 0) return rows
        val suited = AUTOMATIC_ROWS[auto.sumOf { it.steps }.coerceIn(AUTOMATIC_ROWS.indices)]
        return if (AutoSetting.PC_SCREEN in auto) maxOf(suited, PC_ROWS) else suited
    }

    fun sharpWith(auto: Set<AutoSetting>) = sharp || (rows == 0 && rowsWith(auto) < USUAL_ROWS)

    /** Setup programs have small windows with small text, made for a mouse. Fewer rows of pixels make them large enough for a finger. */
    fun forSetup() = copy(rows = SETUP_ROWS, sharp = true, smooth = false, shape = PictureShape.FULL, controls = Controls.TOUCH, bar = Bar.NONE)

    /** The Windows screen for a phone whose screen has these sides in pixels. */
    fun screenMode(longSide: Int, shortSide: Int, hertz: Int, auto: Set<AutoSetting> = emptySet()): ScreenMode {
        val height = minOf(rowsWith(auto), shortSide)
        return when (shape) {
            PictureShape.FULL -> ScreenMode.shapedLike(longSide, shortSide, height, hertz)
            PictureShape.WIDE -> ScreenMode.shapedLike(16 * height, 9 * height, height, hertz)
            PictureShape.CLASSIC -> ScreenMode.shapedLike(4 * height, 3 * height, height, hertz)
        }
    }

    /** How often the phone's screen should change, so that every picture stays equally long, also with those that [smooth] adds. [hold] as in [Conductor]. */
    fun screenHertz(hold: Int = 0): Int {
        val limit = if (hold > 0) minOf(speedLimit, hold) else speedLimit
        val shown = if (smooth && !unevenWithMore(hold)) limit * 2 else limit
        return listOf(60, 90, 120).firstOrNull { it % shown == 0 } ?: 120
    }

    /** At [GOOD], one more picture would have to come after one and a half changes of the screen. Motion is more even without it. */
    fun unevenWithMore(hold: Int) = hold == GOOD && speedLimit >= GOOD

    /**
     * What Wine, the translators, the DirectX layers and the app's own libraries read when a game starts.
     * [Translation.BALANCED] leaves the choice to the app, so [auto] can change it.
     */
    fun environment(auto: Set<AutoSetting> = emptySet()): Map<String, String> = buildMap {
        putAll(
            when (translation) {
                Translation.SAFE -> safeDetails
                Translation.BALANCED -> when {
                    AutoSetting.CAREFUL in auto -> safeDetails
                    AutoSetting.MADE_CODE in auto -> TranslationDetails(memoryOrder = 1, blocks = 0)
                    else -> TranslationDetails()
                }
                Translation.FAST -> TranslationDetails(flags = 0)
                Translation.OWN -> details
            }.environment(),
        )
        put("VKD3D_FRAME_RATE", "$speedLimit")
        tiles.drawing?.let { put("TU_AUTOTUNE_ALGO", it) }
        (shading.pixels ?: "live".takeIf { steady })?.let { put("ANDROPC_SHADING", it) }
        // For games that use OpenGL or Vulkan themselves. Read by speed_limit.h.
        put("ANDROPC_SPEED_LIMIT", "$speedLimit")
        // Read by windows_audio.cpp.
        put("ANDROPC_VOLUME", "$volume")
        put("ANDROPC_SOUND_DELAY", "${soundDelay.milliseconds}")
        if (AutoSetting.DIRECTX in auto) put("RENPY_RENDERER", "angle2")
        // Turnip's own names for its ways to reach all of a large buffer. It uses them by itself for the few games that its
        // makers know of. Every other game would pay for them with slower shaders, so they are only for those that need them.
        if (AutoSetting.LARGE_LISTS in auto) put("tu_enable_texel_buffer_emulation", "true")
        if (AutoSetting.LARGE_BUFFERS in auto) put("tu_enable_ssbo_emulation", "true")
        putAll(readExtra(extra))
    }

    /**
     * The lines of DXVK's file of options. It reads "d3d9" for DirectX 8 and 9, "d3d11" for 10 and 11, and "dxgi" for
     * everything from 10 on. This has to be a file: DXVK ignores a DXVK_CONFIG of 260 characters or more, without a word.
     * [phoneMemory] is in bytes, [cores] are those of the phone's processor.
     */
    fun graphicsConfig(phoneMemory: Long = Long.MAX_VALUE, cores: Int = 8, auto: Set<AutoSetting> = emptySet()): List<String> = buildList {
        fun both(name: String, value: Any, newer: String = "dxgi", newerName: String = name) {
            add("d3d9.$name = $value")
            add("$newer.$newerName = $value")
        }
        both("maxFrameRate", speedLimit)
        // Older games rarely ask for a clear distance, so they get it. In games since DirectX 10 the choice is in their own
        // settings, and forcing it also reaches shadows and effects, where it only costs the graphics chip time.
        if (textureFilter == AUTOMATIC_FILTER) add("d3d9.samplerAnisotropy = $OLD_GAMES_FILTER")
        if (textureFilter > 0) both("samplerAnisotropy", textureFilter, "d3d11")
        if (textureBias != 0) both("samplerLodBias", textureBias / 10.0, "d3d11")
        if (halfPrecision) add("d3d9.useFP16 = True")
        // Turnip draws for DXVK without tiles, see its 00-turnip-defaults.conf. DXVK sees a phone's chip and would still
        // hold work back and record it a second time to suit tiles.
        add("dxvk.tilerMode = ${if (tiles == Tiles.ALWAYS) "True" else "False"}")
        if (quickReaction) both("maxFrameLatency", 1)
        // DXVK prepares every shader a game has, not only those it draws with, on five of eight cores. That heats a phone,
        // which then slows its graphics chip down. With this, two do so, and all five work only on shaders needed now.
        add("dxvk.numCompilerThreads = ${if (shaderThreads > 0) shaderThreads else (cores * 5 / 8).coerceAtLeast(2)}")
        // Frees prepared shaders that nothing is drawn with. They are on the disk and come back from there. God of War had
        // almost 900 MB of them. DXVK does this by itself only in 32-bit games, which run out of addresses.
        if (phoneMemory < PLENTY) add("dxvk.trackPipelineLifetime = True")
        // Always, because a phone's graphics chip shares all of its memory. Games since DirectX 10 would be told of three
        // quarters of it, take as much, and the phone would spend its time moving memory to storage.
        // Older games cannot reach more than 4 GB in all, so they keep what they were measured with.
        add("d3d9.maxAvailableMemory = ${if (videoMemory > 0) videoMemory else MOST_VIDEO_MEMORY}")
        val told = videoMemoryOn(phoneMemory)
        // The layer tells a game of less than this as long as it takes more in all, see engine/native/dxvk.patch.
        val usual = if (AutoSetting.LEAST_MEMORY in auto) told * 2 / 3 else if (AutoSetting.LESS_MEMORY in auto) told * 5 / 6 else told
        add("dxgi.maxDeviceMemory = ${if (videoMemory > 0) videoMemory else usual}")
        // Windows calls half of a PC's memory its graphics card's as well. Games make their buffers for new pictures larger with it.
        toldMemoryWith(phoneMemory, auto)?.let { add("dxgi.maxSharedMemory = ${it / 2}") }
        // Our own, see engine/native/dxvk.patch.
        textureLimit(auto, phoneMemory)?.let { add("d3d11.maxTextureSize = $it") }
        val named = if (card == GraphicsCard.AUTOMATIC && AutoSetting.PC_CARD in auto) GraphicsCard.AMD else card
        if (named != GraphicsCard.AUTOMATIC) {
            both("customVendorId", named.vendor)
            both("customDeviceId", named.device)
            both("customDeviceDesc", "\"${named.label}\"")
        }
    }

    /**
     * Textures have their picture in many sizes, each with a quarter of the pixels of the one before, and a game draws with
     * the one that suits the distance. On a small picture that is rarely the largest, but it takes three quarters of the
     * memory. So the first limit is about the size of the picture, where only what is very near loses something.
     */
    private fun textureLimit(auto: Set<AutoSetting>, phoneMemory: Long): Int? {
        val suited = if (rowsWith(auto) <= 800) 1024 else 2048
        return when {
            largestTexture == WHOLE_TEXTURES -> null
            largestTexture > 0 -> largestTexture
            AutoSetting.SMALLEST_TEXTURES in auto || AutoSetting.LEAST_MEMORY in auto -> suited / 2
            AutoSetting.SMALLER_TEXTURES in auto || AutoSetting.LESS_MEMORY in auto -> suited
            // A heavy game has a small picture here, and hardly ever shows the largest ones. In the first session that counted
            // them, they were 194 MB. Better without them than closed once first.
            AutoSetting.HEAVY_GAME in auto && phoneMemory < PLENTY -> suited
            else -> null
        }
    }

    /** See [PlayOptions.toldMemory]. The player's own choice comes first. */
    fun toldMemoryWith(phoneMemory: Long, auto: Set<AutoSetting>): Int? = if (pcMemory > 0) pcMemory else toldMemory(phoneMemory, auto)

    /**
     * What our DirectX 12 layer needs to know to keep a game within the phone's memory, see playcrest_levels_less() in
     * engine/native/vkd3d.patch. With that version a game puts its textures into memory by itself. [leavesOut]: the graphics
     * driver can keep a texture without its largest sizes. With another one they would only look worse.
     */
    fun graphicsMemory(phoneMemory: Long, auto: Set<AutoSetting>, leavesOut: Boolean): Map<String, String> = if (!leavesOut) emptyMap() else buildMap {
        put("PLAYCREST_FEWER", "1")
        textureLimit(auto, phoneMemory)?.let { put("PLAYCREST_TEXTURES", "$it") }
        if (largestTexture == 0) graphicsCeiling(phoneMemory, auto)?.let { put("PLAYCREST_CEILING", "$it") }
    }

    /** Whether a game with this [auto] should find more free memory than Android leaves by itself. */
    fun makesRoom(phoneMemory: Long, auto: Set<AutoSetting>) = makeRoom && phoneMemory < PLENTY && auto.any {
        it == AutoSetting.HEAVY_GAME || it == AutoSetting.LESS_MEMORY || it == AutoSetting.LEAST_MEMORY || it == AutoSetting.SMALLEST_TEXTURES
    }

    fun toJson(): String = JSONObject()
        .put("pictureRows", rows).put("sharp", sharp).put("shape", shape.name).put("speedLimit", speedLimit).put("smooth", smooth).put("steady", steady)
        .put("filter", textureFilter).put("textureBias", textureBias).put("halfPrecision", halfPrecision)
        .put("tiles", tiles.name).put("shading", shading.name).put("quickReaction", quickReaction).put("card", card.name).put("toldMemory", videoMemory)
        .put("largestTexture", largestTexture).put("pcMemory", pcMemory).put("movedMemory", movedMemory.name).put("memoryAtOnce", memoryAtOnce).put("makeRoom", makeRoom).put("chipTimes", chipTimes)
        .put("driver", driver.name).put("layer", layer.name).put("shaderThreads", shaderThreads).put("windows", windows.name)
        .put("translation", translation.name).put("translator", translator.name).put("cores", cores)
        .put("memoryOrder", details.memoryOrder).put("flags", details.flags).put("blocks", details.blocks)
        .put("quickReturns", details.quickReturns).put("exactRounding", details.exactRounding)
        .put("exactNan", details.exactNan).put("doublePrecision", details.doublePrecision)
        .put("volume", volume).put("soundDelay", soundDelay.name)
        .put("controls", controls.name).put("buttonSize", buttonSize).put("buttonOpacity", buttonOpacity)
        .put("mouseSpeed", mouseSpeed).put("vibration", vibration)
        .put("bar", bar.name).put("extra", extra)
        .toString()

    companion object {
        val ROWS = listOf(600, 720, 800, 900, 1080)
        val SPEED_LIMITS = listOf(30, 40, 60, 90, 120)
        const val AUTOMATIC_FILTER = -1
        private const val OLD_GAMES_FILTER = 16
        val TEXTURE_FILTERS = listOf(AUTOMATIC_FILTER, 0, 2, 4, 8, 16)
        val VIDEO_MEMORY = listOf(1024, 2048, 3072, 4096)
        const val WHOLE_TEXTURES = 16384
        val LARGEST_TEXTURES = listOf(WHOLE_TEXTURES, 2048, 1024, 512, 256)
        val PC_MEMORY = listOf(4096, 6144, 8192, 12288, 16384)
        val SHADER_THREADS = 1..8
        /** About 1.5 times as large as usual on a phone. The usual wizard has 360 rows, the largest ones about 500. */
        private const val SETUP_ROWS = 540

        const val USUAL_ROWS = 900

        /** What the app chooses from. Each has about two thirds of the pixels of the one before. */
        val AUTOMATIC_ROWS = listOf(USUAL_ROWS, 720, 600)

        /** Hardly any PC of the last fifteen years has a screen with fewer, so some games do not expect one. */
        const val PC_ROWS = 720

        /** The least pictures per second that every game should keep up. */
        const val STEADY = 30

        /** What a heavy game should reach on a fast phone. Every picture then stays for three changes of a screen with 120 Hz. */
        const val GOOD = 40
        private const val MOST_VIDEO_MEMORY = 4096

        /** A phone with this much memory, in bytes, has room for a heavy game and everything prepared for it. */
        private const val PLENTY = 14_000_000_000

        /**
         * What games are told on a phone with this much memory. The graphics chip, the game, Windows and Android share it all,
         * and a game takes about as much again for itself. Phones report a little less than they are sold with.
         */
        fun videoMemoryOn(phoneMemory: Long): Int = when (phoneMemory / 1e9) {
            in 0.0..<7.0 -> 1024
            in 7.0..<10.0 -> 2048
            in 10.0..<PLENTY / 1e9 -> 3072
            else -> MOST_VIDEO_MEMORY
        }

        /**
         * How much memory Windows tells games of, in MB, or null for all that the phone has. Android and the graphics chip take a
         * large part of it, which a game cannot know. So one that Android has closed for memory more than once gets to see a PC with
         * 8 GB, the least that large games ask for.
         */
        fun toldMemory(phoneMemory: Long, auto: Set<AutoSetting>): Int? =
            SMALL_PC.takeIf { AutoSetting.LEAST_MEMORY in auto && phoneMemory in SMALL_PC * 1_048_576L..<PLENTY }

        private const val SMALL_PC = 8192

        /**
         * How much graphics memory a game with DirectX 12 may take, in MB, before it gets smaller textures, or null for a phone
         * with enough of everything. Two games on a phone with 11,084 MB for Linux show what is left: with 3,000 MB for the
         * graphics chip one was played for ten minutes, and with 3,600 Android ended programs all the time, and then the other game.
         */
        fun graphicsCeiling(phoneMemory: Long, auto: Set<AutoSetting>): Int? {
            if (phoneMemory >= PLENTY) return null
            val usual = (phoneMemory / 1_048_576 - FOR_THE_REST).toInt().coerceAtLeast(1024)
            return if (AutoSetting.LEAST_MEMORY in auto) usual * 2 / 3 else if (AutoSetting.LESS_MEMORY in auto) usual * 5 / 6 else usual
        }

        /** In MB: Android, and the game's own part. */
        private const val FOR_THE_REST = 8600

        val BUTTON_SIZE = 70..115
        val BUTTON_OPACITY = 20..100
        val MOUSE_SPEED = 25..300

        /** What is missing or unknown in [text], such as after an update, gets its usual value. */
        fun fromJson(text: String): PlayOptions {
            val o = try {
                JSONObject(text)
            } catch (_: JSONException) {
                return PlayOptions()
            }
            val usual = PlayOptions()
            fun number(key: String, usual: Int, allowed: (Int) -> Boolean) = o.optInt(key, usual).takeIf(allowed) ?: usual
            return PlayOptions(
                // Up to 0.7.0 the usual values were saved as if they had been chosen. Those under the old names mean nothing.
                rows = number("pictureRows", o.optInt("rows").takeIf { it in ROWS && it != USUAL_ROWS } ?: usual.rows) { it in ROWS || it == 0 },
                sharp = o.optBoolean("sharp", usual.sharp),
                smooth = o.optBoolean("smooth", usual.smooth),
                steady = o.optBoolean("steady", usual.steady),
                shape = o.choice("shape", usual.shape),
                speedLimit = number("speedLimit", usual.speedLimit) { it in SPEED_LIMITS },
                // Up to 0.7.0, 16 was the usual value, and it was saved as if it had been chosen.
                textureFilter = number("filter", o.optInt("textureFilter", 16).takeIf { it in TEXTURE_FILTERS && it != 16 } ?: usual.textureFilter) {
                    it in TEXTURE_FILTERS
                },
                textureBias = number("textureBias", usual.textureBias) { it in -20..10 },
                halfPrecision = o.optBoolean("halfPrecision", usual.halfPrecision),
                tiles = o.choice("tiles", usual.tiles),
                shading = o.choice("shading", usual.shading),
                quickReaction = o.optBoolean("quickReaction", usual.quickReaction),
                card = o.choice("card", usual.card),
                videoMemory = number("toldMemory", o.optInt("videoMemory").takeIf { it in VIDEO_MEMORY && it != MOST_VIDEO_MEMORY } ?: usual.videoMemory) {
                    it in VIDEO_MEMORY || it == 0
                },
                largestTexture = number("largestTexture", usual.largestTexture) { it in LARGEST_TEXTURES },
                pcMemory = number("pcMemory", usual.pcMemory) { it in PC_MEMORY || it == 0 },
                movedMemory = o.choice("movedMemory", usual.movedMemory),
                memoryAtOnce = o.optBoolean("memoryAtOnce", usual.memoryAtOnce),
                makeRoom = o.optBoolean("makeRoom", usual.makeRoom),
                chipTimes = o.optBoolean("chipTimes", usual.chipTimes),
                // Up to 0.9.11 there was only one switch for it.
                driver = o.choice("driver", if (o.optBoolean("olderDriver")) Driver.OLDER else usual.driver),
                layer = o.choice("layer", usual.layer),
                shaderThreads = number("shaderThreads", usual.shaderThreads) { it in SHADER_THREADS || it == 0 },
                windows = o.choice("windows", usual.windows),
                translation = o.choice("translation", usual.translation),
                translator = o.choice("translator", usual.translator),
                cores = number("cores", usual.cores) { it in 0..64 },
                details = TranslationDetails(
                    memoryOrder = number("memoryOrder", usual.details.memoryOrder) { it in 0..3 },
                    flags = number("flags", usual.details.flags) { it in 0..2 },
                    blocks = number("blocks", usual.details.blocks) { it in 0..3 },
                    quickReturns = o.optBoolean("quickReturns", usual.details.quickReturns),
                    exactRounding = o.optBoolean("exactRounding", usual.details.exactRounding),
                    exactNan = o.optBoolean("exactNan", usual.details.exactNan),
                    doublePrecision = o.optBoolean("doublePrecision", usual.details.doublePrecision),
                ),
                volume = number("volume", usual.volume) { it in 0..100 },
                soundDelay = o.choice("soundDelay", usual.soundDelay),
                controls = o.choice("controls", usual.controls),
                buttonSize = number("buttonSize", usual.buttonSize) { it in BUTTON_SIZE },
                buttonOpacity = number("buttonOpacity", usual.buttonOpacity) { it in BUTTON_OPACITY },
                mouseSpeed = number("mouseSpeed", usual.mouseSpeed) { it in MOUSE_SPEED },
                vibration = o.optBoolean("vibration", usual.vibration),
                bar = o.choice("bar", usual.bar),
                extra = o.optString("extra", usual.extra),
            )
        }

        private inline fun <reified T : Enum<T>> JSONObject.choice(key: String, usual: T): T =
            enumValues<T>().find { it.name == optString(key) } ?: usual

        private val safeDetails = TranslationDetails(2, 2, 0, quickReturns = false, exactRounding = true, exactNan = true, doublePrecision = true)

        private val extraLine = Regex("""\s*([A-Za-z_][A-Za-z0-9_]*)\s*=(.*)""")

        internal fun readExtra(text: String): Map<String, String> =
            text.lines().mapNotNull { extraLine.matchEntire(it) }.associate { it.groupValues[1] to it.groupValues[2].trim() }

        /** The lines that [readExtra] cannot use. */
        fun wrongExtra(text: String): List<String> =
            text.lines().filter { it.isNotBlank() && !it.trim().startsWith("#") && !extraLine.matches(it) }
    }
}
