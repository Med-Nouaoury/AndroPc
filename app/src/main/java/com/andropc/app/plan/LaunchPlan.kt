package com.andropc.app.plan

import com.andropc.app.device.DeviceReport
import com.andropc.app.device.DeviceVerdict
import com.andropc.app.device.GpuFamily
import com.andropc.app.library.GameScan
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch

enum class GraphicsLayer { DXVK_2, DXVK_1, VKD3D_PROTON, WINED3D, OPENGL, NATIVE_VULKAN }

enum class PlanWarning {
    DEVICE_UNSUPPORTED,
    ANTI_CHEAT,
    D3D12_NEEDS_VULKAN_1_3,
    HEAVY_FOR_RAM,
    UNKNOWN_GRAPHICS,
    GUESSED_GRAPHICS,
    UNKNOWN_CPU,
    NEEDS_DOTNET,
}

data class LaunchPlan(
    val translatesCpu: Boolean,
    val api: GraphicsApi?,
    val layer: GraphicsLayer?,
    val warnings: List<PlanWarning>,
    /** Whether this version of Playcrest has everything the game needs. */
    val canStart: Boolean,
)

/** Chooses the components a game needs on this phone, so the user has nothing to configure. */
object LaunchPlanner {
    /** What the app has libraries for, see engine/wine.py. */
    private val started = setOf(GraphicsApi.VULKAN, GraphicsApi.D3D8, GraphicsApi.D3D9, GraphicsApi.D3D10, GraphicsApi.D3D11, GraphicsApi.D3D12)

    /** From lightest to heaviest to translate; a game that offers several gets the first. */
    private val preference = listOf(
        GraphicsApi.VULKAN,
        GraphicsApi.D3D11,
        GraphicsApi.D3D10,
        GraphicsApi.D3D9,
        GraphicsApi.D3D8,
        GraphicsApi.D3D12,
        GraphicsApi.OPENGL,
        GraphicsApi.DIRECTDRAW,
    )

    fun plan(game: GameScan, device: DeviceReport): LaunchPlan {
        val api = preference.firstOrNull { it in game.apis }
        val gpu = device.gpu
        val vulkan13 = gpu != null && gpu.supportsVulkan(1, 3)
        val layer = when (api) {
            null -> null
            GraphicsApi.VULKAN -> GraphicsLayer.NATIVE_VULKAN
            GraphicsApi.D3D12 -> GraphicsLayer.VKD3D_PROTON
            GraphicsApi.OPENGL -> GraphicsLayer.OPENGL
            GraphicsApi.DIRECTDRAW -> GraphicsLayer.WINED3D
            else -> if (vulkan13 && gpu!!.robustness2) GraphicsLayer.DXVK_2 else GraphicsLayer.DXVK_1
        }
        return LaunchPlan(
            // The graphics driver that comes with the app is for Adreno chips.
            // Programs that only open the game do not show which graphics it uses.
            canStart = device.verdict != DeviceVerdict.UNSUPPORTED && gpu?.family == GpuFamily.ADRENO &&
                (api == null || api in started) &&
                (game.arch == CpuArch.X86_64 || game.arch == CpuArch.X86 && api != GraphicsApi.D3D12),
            translatesCpu = game.arch != CpuArch.ARM64,
            api = api,
            layer = layer,
            warnings = buildList {
                if (device.verdict == DeviceVerdict.UNSUPPORTED) add(PlanWarning.DEVICE_UNSUPPORTED)
                if (game.antiCheat.isNotEmpty()) add(PlanWarning.ANTI_CHEAT)
                if (game.arch == CpuArch.OTHER) add(PlanWarning.UNKNOWN_CPU)
                if (api == GraphicsApi.D3D12 && !vulkan13) add(PlanWarning.D3D12_NEEDS_VULKAN_1_3)
                if (api == GraphicsApi.D3D12 && device.totalRamBytes < 7_000_000_000L) {
                    add(PlanWarning.HEAVY_FOR_RAM)
                }
                if (game.isDotNet) add(PlanWarning.NEEDS_DOTNET)
                if (api == null) add(PlanWarning.UNKNOWN_GRAPHICS)
                if (game.apisGuessed) add(PlanWarning.GUESSED_GRAPHICS)
            },
        )
    }
}
