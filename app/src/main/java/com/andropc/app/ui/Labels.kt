package com.andropc.app.ui

import androidx.annotation.StringRes
import androidx.compose.runtime.Composable
import androidx.compose.ui.res.stringResource
import com.andropc.app.R
import com.andropc.app.device.DeviceProblem
import com.andropc.app.device.DeviceVerdict
import com.andropc.app.library.Game
import com.andropc.app.library.GameEngine
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch
import com.andropc.app.plan.GameKind
import com.andropc.app.plan.Need
import com.andropc.app.plan.PlanWarning
import com.andropc.app.plan.Problem
import com.andropc.app.plan.Redistributable
import com.andropc.app.play.AutoSetting

val CpuArch.label: Int
    @StringRes get() = when (this) {
        CpuArch.X86 -> R.string.arch_x86
        CpuArch.X86_64 -> R.string.arch_x64
        CpuArch.ARM64 -> R.string.arch_arm64
        CpuArch.OTHER -> R.string.arch_other
    }

/** Product names, the same in every language. */
val GraphicsApi.label: String
    get() = when (this) {
        GraphicsApi.DIRECTDRAW -> "DirectDraw"
        GraphicsApi.D3D8 -> "DirectX 8"
        GraphicsApi.D3D9 -> "DirectX 9"
        GraphicsApi.D3D10 -> "DirectX 10"
        GraphicsApi.D3D11 -> "DirectX 11"
        GraphicsApi.D3D12 -> "DirectX 12"
        GraphicsApi.OPENGL -> "OpenGL"
        GraphicsApi.VULKAN -> "Vulkan"
    }

val GameEngine.label: String
    get() = when (this) {
        GameEngine.UNITY -> "Unity"
        GameEngine.UNREAL -> "Unreal Engine"
        GameEngine.GAME_MAKER -> "GameMaker"
        GameEngine.RPG_MAKER -> "RPG Maker"
        GameEngine.RPG_MAKER_MV -> "RPG Maker MV"
        GameEngine.RENPY -> "Ren'Py"
        GameEngine.GODOT -> "Godot"
        GameEngine.XNA -> "XNA"
    }

val AutoSetting.label: Int
    @StringRes get() = when (this) {
        AutoSetting.MADE_CODE -> R.string.auto_code
        AutoSetting.FLAT_PICTURES -> R.string.auto_flat
        AutoSetting.KEYBOARD -> R.string.auto_keyboard
        AutoSetting.TOUCH -> R.string.auto_touch
        AutoSetting.DIRECTX -> R.string.auto_directx
        AutoSetting.FEW_SIZES -> R.string.auto_sizes
        AutoSetting.HEAVY_GAME -> R.string.auto_heavy
        AutoSetting.SMALL_CHIP -> R.string.auto_chip
        AutoSetting.FEWER_PIXELS, AutoSetting.FEWEST_PIXELS -> R.string.auto_pixels
        AutoSetting.STEADY -> R.string.auto_steady
        AutoSetting.LIGHTER, AutoSetting.LIGHTEST -> R.string.auto_lighter
        AutoSetting.FULL_SHADING -> R.string.auto_full
        AutoSetting.MORE_PIXELS, AutoSetting.MOST_PIXELS -> R.string.auto_more
        AutoSetting.SMALLER_TEXTURES, AutoSetting.SMALLEST_TEXTURES -> R.string.auto_textures
        AutoSetting.LESS_MEMORY, AutoSetting.LEAST_MEMORY -> R.string.auto_memory
        AutoSetting.LARGE_LISTS, AutoSetting.LARGE_BUFFERS -> R.string.auto_buffers
        AutoSetting.KNOWN_WAYS -> R.string.auto_known
        AutoSetting.OTHER_DRIVER -> R.string.auto_driver
        AutoSetting.CAREFUL -> R.string.auto_careful
        AutoSetting.OTHER_TRANSLATOR -> R.string.auto_translator
        AutoSetting.OTHER_LAYER -> R.string.auto_layer
        AutoSetting.PC_SCREEN -> R.string.auto_screen
        AutoSetting.PC_CARD -> R.string.auto_card
    }

/** Product names, the same in every language. */
val Redistributable.label: String
    get() = when (this) {
        Redistributable.VISUAL_CPP -> "Visual C++"
        Redistributable.PHYSX -> "PhysX"
        Redistributable.OPENAL -> "OpenAL"
        Redistributable.DIRECTX -> "DirectX"
    }

@Composable
fun Problem.text(): String = when (this) {
    is Problem.MissingLibraries -> stringResource(R.string.problem_libraries, names.joinToString())
    is Problem.MissingFunction -> stringResource(R.string.problem_function, name)
    is Problem.NoGraphics -> stringResource(R.string.problem_graphics)
    Problem.Refused -> stringResource(R.string.problem_refused)
    is Problem.Crash -> program?.let { stringResource(R.string.problem_crash, it) } ?: stringResource(R.string.problem_crash_unknown)
}

/** Above what [AutoSetting]s do for a game. */
@Composable
fun autoTitle(game: Game) = game.scan.engine?.let { stringResource(R.string.auto_title, it.label) } ?: stringResource(R.string.auto_title_unknown)

val PlanWarning.label: Int
    @StringRes get() = when (this) {
        PlanWarning.DEVICE_UNSUPPORTED -> R.string.warn_device
        PlanWarning.ANTI_CHEAT -> R.string.warn_anticheat
        PlanWarning.D3D12_NEEDS_VULKAN_1_3 -> R.string.warn_d3d12
        PlanWarning.HEAVY_FOR_RAM -> R.string.warn_ram
        PlanWarning.UNKNOWN_GRAPHICS -> R.string.warn_unknown_graphics
        PlanWarning.GUESSED_GRAPHICS -> R.string.warn_guessed
        PlanWarning.UNKNOWN_CPU -> R.string.warn_cpu
        PlanWarning.NEEDS_DOTNET -> R.string.warn_dotnet
    }

val DeviceVerdict.label: Int
    @StringRes get() = when (this) {
        DeviceVerdict.GOOD -> R.string.verdict_good
        DeviceVerdict.LIMITED -> R.string.verdict_limited
        DeviceVerdict.UNSUPPORTED -> R.string.verdict_unsupported
    }

val DeviceProblem.label: Int
    @StringRes get() = when (this) {
        DeviceProblem.NOT_ARM64 -> R.string.problem_arm64
        DeviceProblem.LARGE_PAGES -> R.string.problem_pages
        DeviceProblem.NO_VULKAN -> R.string.problem_no_vulkan
        DeviceProblem.OLD_VULKAN -> R.string.problem_old_vulkan
        DeviceProblem.VULKAN_BELOW_1_3 -> R.string.problem_vulkan13
        DeviceProblem.NO_BC_TEXTURES -> R.string.problem_bc
        DeviceProblem.LOW_RAM -> R.string.problem_ram
        DeviceProblem.LOW_STORAGE -> R.string.problem_storage
    }

val GameKind.label: Int
    @StringRes get() = when (this) {
        GameKind.UNITY -> R.string.kind_unity
        GameKind.UNREAL -> R.string.kind_unreal
        GameKind.GAME_MAKER -> R.string.kind_game_maker
        GameKind.NOVELS -> R.string.kind_novels
        GameKind.GODOT -> R.string.kind_godot
        GameKind.DOTNET -> R.string.kind_dotnet
        GameKind.STUDIO -> R.string.kind_studio
        GameKind.OLD -> R.string.kind_old
        GameKind.STORES -> R.string.kind_stores
    }

@Composable
fun Need.text(): String = when (this) {
    Need.WINDOWS_32 -> stringResource(R.string.need_32)
    Need.WINDOWS_64 -> stringResource(R.string.need_64)
    Need.DIRECTX_7 -> "DirectX 7"
    Need.DIRECTX_8 -> "DirectX 8"
    Need.DIRECTX_9 -> "DirectX 9"
    Need.DIRECTX_10 -> "DirectX 10"
    Need.DIRECTX_11 -> "DirectX 11"
    Need.DIRECTX_12 -> "DirectX 12"
    Need.OPENGL -> "OpenGL"
    Need.VULKAN -> "Vulkan"
    Need.SOUND -> stringResource(R.string.need_sound)
    Need.VIDEO -> stringResource(R.string.need_video)
    Need.TEXT -> stringResource(R.string.need_text)
    Need.LIBRARIES -> stringResource(R.string.need_libraries)
    Need.CONTROLLERS -> stringResource(R.string.need_controllers)
    Need.DOTNET -> ".NET"
    Need.SECURE -> stringResource(R.string.need_secure)
}
