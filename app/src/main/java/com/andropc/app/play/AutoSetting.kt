package com.andropc.app.play

import com.andropc.app.device.GpuInfo
import com.andropc.app.library.GameEngine
import com.andropc.app.library.GameScan
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch

/**
 * What the app sets by itself for a game, because its engine needs it or gains nothing from the usual value. The [steps]
 * of all that apply are added up, and each makes the picture one size smaller, see [PlayOptions.rowsWith].
 */
enum class AutoSetting(val steps: Int = 0) {
    /** These write code while they run, from several threads. Box64's notes advise smaller blocks and stricter memory for them. */
    MADE_CODE,

    /** Their pictures always face the player, so a filter for slanted surfaces is only work. */
    FLAT_PICTURES,

    /** They ask for controllers in a way that the app's own one does not answer. */
    KEYBOARD,

    /** Everything in them can be clicked. */
    TOUCH,

    /** They take OpenGL first, but offer DirectX, which has the shorter way to the phone's screen. */
    DIRECTX,

    /** Many of the DirectX 9 age remember the size of their picture by its place in Windows' list. In a short list ours has a fixed one. */
    FEW_SIZES,

    /** A large game of the last years, made for graphics chips several times as fast as a phone's. */
    HEAVY_GAME(2),

    /** This phone's graphics chip is slower than those that the usual picture was chosen for. */
    SMALL_CHIP(1),

    /** Learned from play: the graphics chip could not keep up, with one size or by far. See [Recovery.pictureAfter]. */
    FEWER_PIXELS(1),
    FEWEST_PIXELS(2),

    /** Learned from play: the graphics chip has time left. */
    MORE_PIXELS(-1),
    MOST_PIXELS(-2),

    /** Learned from play, and where the next one begins: held at [PlayOptions.STEADY] pictures per second, see [Conductor]. */
    STEADY,

    /** The same for [Shading.HALF] and [Shading.QUARTER], which made this game's pictures faster on this phone. */
    LIGHTER,
    LIGHTEST,

    /** Lighter shading than now did not, so it is not tried again. */
    FULL_SHADING,

    /** Only after Android closed the game because memory ran out, once or again. See [PlayOptions.textureLimit]. */
    SMALLER_TEXTURES,
    SMALLEST_TEXTURES,

    /** The same for games that use DirectX 12. They are also told of less graphics memory, see [PlayOptions.graphicsConfig] and [PlayOptions.graphicsMemory]. */
    LESS_MEMORY,
    LEAST_MEMORY,

    /** The game uses buffers that the chip cannot reach in its usual way, see [LargeBuffers]: typed ones, and all others. */
    LARGE_LISTS,
    LARGE_BUFFERS,

    /**
     * Only after a crash, or when the graphics chip stopped: the app's own graphics driver, but with none of the new ways that
     * the test on this phone had chosen. It keeps what saves memory. See [com.andropc.app.engine.DriverChoice] and [Recovery].
     */
    KNOWN_WAYS,

    /** Only when that did not help: the ready-made graphics driver, see [Driver.OLDER]. It costs memory. See [Recovery]. */
    OTHER_DRIVER,

    /** Only after a crash that [OTHER_DRIVER] did not end: like [Translation.SAFE]. See [Recovery]. */
    CAREFUL,

    /** Only after a crash that [CAREFUL] did not end: the older version of FEX, for 64-bit games. See [Recovery]. */
    OTHER_TRANSLATOR,

    /** Only when DXVK cannot draw: Wine's own DirectX, on top of OpenGL. See [Recovery]. */
    OTHER_LAYER,

    /** Only after the game itself did not accept the card or the screen: at least [PlayOptions.PC_ROWS] rows. See [Recovery]. */
    PC_SCREEN,

    /** Only when that did not help: the game is told of a card that was made for PCs, [GraphicsCard.AMD]. See [Recovery]. */
    PC_CARD;

    /** Whether a game with these [options] really runs with it. The player's own choices come first. */
    fun worksWith(options: PlayOptions) = when (this) {
        MADE_CODE, CAREFUL -> options.translation == Translation.BALANCED
        FLAT_PICTURES -> options.textureFilter == 0
        KEYBOARD -> options.controls == Controls.KEYBOARD
        TOUCH -> options.controls == Controls.TOUCH
        DIRECTX -> options.environment(setOf(this)).let { it == options.environment() + ("RENPY_RENDERER" to "angle2") }
        HEAVY_GAME, SMALL_CHIP, FEWER_PIXELS, FEWEST_PIXELS, MORE_PIXELS, MOST_PIXELS, PC_SCREEN -> options.rows == 0
        PC_CARD -> options.card == GraphicsCard.AUTOMATIC
        STEADY, LIGHTER, LIGHTEST, FULL_SHADING -> options.steady
        SMALLER_TEXTURES, SMALLEST_TEXTURES -> options.largestTexture == 0
        LESS_MEMORY, LEAST_MEMORY -> options.videoMemory == 0 || options.largestTexture == 0
        KNOWN_WAYS, OTHER_DRIVER -> options.driver == Driver.AUTOMATIC
        OTHER_TRANSLATOR -> options.translator == Translator.AUTOMATIC
        OTHER_LAYER -> options.layer == Layer.AUTOMATIC
        FEW_SIZES, LARGE_LISTS, LARGE_BUFFERS -> true
    }

    companion object {
        private val newer = setOf(GraphicsApi.D3D10, GraphicsApi.D3D11, GraphicsApi.D3D12, GraphicsApi.VULKAN)

        /** Those that [Recovery.pictureAfter] chooses one of. */
        val learnedPictures = setOf(MOST_PIXELS, MORE_PIXELS, FEWER_PIXELS, FEWEST_PIXELS)

        /** Those that [Conductor] finds out. */
        val conducted = setOf(STEADY, LIGHTER, LIGHTEST, FULL_SHADING)

        /** Those that go again by themselves when the graphics chip has time left. */
        private val corrected = learnedPictures + setOf(STEADY, LIGHTER, LIGHTEST)

        /** Those that only a crash speaks for. See [LearnedStore.forStart]. */
        val afterCrashes = setOf(KNOWN_WAYS, OTHER_DRIVER, CAREFUL, OTHER_TRANSLATOR)

        /**
         * Those that outlive an update of the app. Nobody should lose a fight again to find out about the phone's memory, or
         * answer the same window of a game again.
         */
        val lasting = corrected + setOf(SMALLER_TEXTURES, SMALLEST_TEXTURES, LESS_MEMORY, LEAST_MEMORY, LARGE_LISTS, LARGE_BUFFERS, PC_SCREEN, PC_CARD)

        /**
         * What can make this game take less memory, each as a first and a second step. Our DirectX layers for 64-bit games can
         * leave out parts of textures. With DirectX 12 a game also decides by what it is told. A game with both may use either.
         */
        fun savingMemory(scan: GameScan): List<Pair<AutoSetting, AutoSetting>> = buildList {
            if (scan.arch != CpuArch.X86_64) return@buildList
            if (scan.apis.isEmpty() || GraphicsApi.D3D11 in scan.apis || GraphicsApi.D3D10 in scan.apis) add(SMALLER_TEXTURES to SMALLEST_TEXTURES)
            if (GraphicsApi.D3D12 in scan.apis) add(LESS_MEMORY to LEAST_MEMORY)
        }

        /** Files of this size, in bytes, are mostly pictures and models in a detail that costs the graphics chip time. */
        private const val HEAVY_BYTES = 20_000_000_000

        /** [gpu] is the phone's, or null while it is not known. */
        fun of(scan: GameScan, gpu: GpuInfo? = null): Set<AutoSetting> = buildSet {
            val modern = scan.arch == CpuArch.X86_64 && (scan.apis.isEmpty() || scan.apis.any { it in newer })
            if (modern && (scan.bytes ?: 0) >= HEAVY_BYTES) add(HEAVY_GAME)
            if (gpu != null && isSmall(gpu)) add(SMALL_CHIP)
            // Box64 translates 32-bit programs. FEX, for the others, is strict enough as it is. Being made in .NET is not
            // enough: such a program may only open a game, which would then run slower for nothing.
            val makesCode = scan.engine == GameEngine.UNITY || scan.engine == GameEngine.XNA
            if (scan.arch == CpuArch.X86 && makesCode) add(MADE_CODE)
            // Newer games remember the numbers, and older ones may insist on a size. Nothing is known about games behind a launcher.
            if (scan.apis.isEmpty() || (GraphicsApi.D3D9 in scan.apis && scan.apis.none { it in newer })) add(FEW_SIZES)
            when (scan.engine) {
                GameEngine.GAME_MAKER, GameEngine.RPG_MAKER_MV -> add(FLAT_PICTURES)
                GameEngine.RPG_MAKER -> addAll(listOf(FLAT_PICTURES, KEYBOARD))
                GameEngine.RENPY -> addAll(listOf(FLAT_PICTURES, TOUCH, DIRECTX))
                else -> Unit
            }
        }

        /** The usual picture was measured on an Adreno 750. Chips from 740 on are close to it, but the 800 series starts again below. */
        private fun isSmall(gpu: GpuInfo): Boolean {
            val model = Regex("""Adreno\D*(\d{3})\b""").find(gpu.name)?.groupValues?.get(1)?.toInt() ?: return false
            return model < 740 || model in 800..819
        }
    }
}

/** These options with what [auto] changes. What the player has already changed stays. */
fun PlayOptions.suitedTo(auto: Set<AutoSetting>): PlayOptions {
    val usual = PlayOptions()
    return copy(
        textureFilter = if (AutoSetting.FLAT_PICTURES in auto && textureFilter == usual.textureFilter) 0 else textureFilter,
        controls = when {
            controls != usual.controls -> controls
            AutoSetting.TOUCH in auto -> Controls.TOUCH
            AutoSetting.KEYBOARD in auto -> Controls.KEYBOARD
            else -> controls
        },
    )
}
