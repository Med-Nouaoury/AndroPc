package com.andropc.app.ui

import androidx.annotation.StringRes
import com.andropc.app.R
import com.andropc.app.device.DeviceProblem
import com.andropc.app.device.DeviceVerdict
import com.andropc.app.library.GameEngine
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch
import com.andropc.app.plan.PlanWarning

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
    }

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
