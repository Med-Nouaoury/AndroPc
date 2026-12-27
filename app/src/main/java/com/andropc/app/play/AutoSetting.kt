package com.andropc.app.play

import com.andropc.app.library.GameEngine
import com.andropc.app.library.GameScan
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch

/** What the app sets by itself for a game, because its engine needs it or gains nothing from the usual value. */
enum class AutoSetting {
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

    /** Only when the graphics chip could not keep up: a smaller picture, drawn larger with clear edges. See [Recovery]. */
    FEWER_PIXELS,

    /** Only after a crash: like [Translation.SAFE]. See [Recovery]. */
    CAREFUL,

    /** Only when DXVK cannot draw: Wine's own DirectX, on top of OpenGL. See [Recovery]. */
    OTHER_LAYER;

    /** Whether a game with these [options] really runs with it. The player's own choices come first. */
    fun worksWith(options: PlayOptions) = when (this) {
        MADE_CODE, CAREFUL -> options.translation == Translation.BALANCED
        FLAT_PICTURES -> options.textureFilter == 0
        KEYBOARD -> options.controls == Controls.KEYBOARD
        TOUCH -> options.controls == Controls.TOUCH
        DIRECTX -> options.environment(setOf(this)).let { it == options.environment() + ("RENPY_RENDERER" to "angle2") }
        FEWER_PIXELS -> options.rows == 0
        FEW_SIZES, OTHER_LAYER -> true
    }

    companion object {
        private val newer = setOf(GraphicsApi.D3D10, GraphicsApi.D3D11, GraphicsApi.D3D12, GraphicsApi.VULKAN)

        fun of(scan: GameScan): Set<AutoSetting> = buildSet {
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
