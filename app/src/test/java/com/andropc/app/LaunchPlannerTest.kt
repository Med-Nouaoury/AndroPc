package com.andropc.app

import com.andropc.app.device.DeviceProblem
import com.andropc.app.device.DeviceReport
import com.andropc.app.device.DeviceVerdict
import com.andropc.app.device.GpuFamily
import com.andropc.app.device.GpuInfo
import com.andropc.app.library.AntiCheat
import com.andropc.app.library.GameScan
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch
import com.andropc.app.plan.GraphicsLayer
import com.andropc.app.plan.LaunchPlanner
import com.andropc.app.plan.PlanWarning
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class LaunchPlannerTest {
    private val adreno = GpuInfo.parse(
        "name=Adreno (TM) 740\nvendor=20803\ntype=1\napi=1.3.128\ndriver=Qualcomm\n" +
            "bc=1\ngeometry=1\nclipDistance=1\ntransformFeedback=1\nrobustness2=1\n",
    )!!
    private val phone = DeviceReport(
        "Phone", null, "15", true, 12_000_000_000, 60_000_000_000, 4096, adreno,
    )

    private fun game(vararg apis: GraphicsApi) = GameScan(
        "g.exe", listOf("g.exe"), CpuArch.X86_64, apis.toSet(), false, null, emptySet(), false,
    )

    @Test
    fun readsProbeOutput() {
        assertEquals(GpuFamily.ADRENO, adreno.family)
        assertTrue(adreno.supportsVulkan(1, 3))
        assertEquals("Qualcomm", adreno.driver)
        assertNull(GpuInfo.parse(""))
    }

    @Test
    fun judgesPhones() {
        assertEquals(DeviceVerdict.GOOD, phone.verdict)
        assertEquals(DeviceVerdict.UNSUPPORTED, phone.copy(pageSizeBytes = 16384).verdict)
        val mali = phone.copy(gpu = adreno.copy(vendorId = 0x13B5, apiMinor = 1, textureCompressionBc = false))
        assertEquals(DeviceVerdict.LIMITED, mali.verdict)
        assertEquals(listOf(DeviceProblem.VULKAN_BELOW_1_3, DeviceProblem.NO_BC_TEXTURES), mali.problems)
        assertEquals(listOf(DeviceProblem.NO_VULKAN), phone.copy(gpu = null).problems)
    }

    @Test
    fun choosesLayerForGameAndPhone() {
        fun layer(device: DeviceReport, vararg apis: GraphicsApi) =
            LaunchPlanner.plan(game(*apis), device).layer
        val old = phone.copy(gpu = adreno.copy(apiMinor = 1))
        assertEquals(GraphicsLayer.DXVK_2, layer(phone, GraphicsApi.D3D9))
        assertEquals(GraphicsLayer.DXVK_1, layer(old, GraphicsApi.D3D11))
        assertEquals(GraphicsLayer.DXVK_2, layer(phone, GraphicsApi.D3D12, GraphicsApi.D3D11))
        assertEquals(GraphicsLayer.VKD3D_PROTON, layer(phone, GraphicsApi.D3D12))
        assertNull(layer(phone))
    }

    @Test
    fun warnsAboutWhatWillStopTheGame() {
        val old = phone.copy(gpu = adreno.copy(apiMinor = 1), totalRamBytes = 6_000_000_000)
        val scan = game(GraphicsApi.D3D12).copy(antiCheat = setOf(AntiCheat.BATTLEYE))
        assertEquals(
            listOf(PlanWarning.ANTI_CHEAT, PlanWarning.D3D12_NEEDS_VULKAN_1_3, PlanWarning.HEAVY_FOR_RAM),
            LaunchPlanner.plan(scan, old).warnings,
        )
        assertEquals(emptyList<PlanWarning>(), LaunchPlanner.plan(game(GraphicsApi.D3D11), phone).warnings)
    }

    @Test
    fun startsOnlyWhatIsComplete() {
        val game = game(GraphicsApi.D3D9).copy(arch = CpuArch.X86)
        assertTrue(LaunchPlanner.plan(game, phone).canStart)
        assertTrue(LaunchPlanner.plan(game.copy(arch = CpuArch.X86_64), phone).canStart)
        assertTrue(LaunchPlanner.plan(game.copy(apis = setOf(GraphicsApi.D3D11)), phone).canStart)
        assertTrue(LaunchPlanner.plan(game(GraphicsApi.D3D12), phone).canStart)
        assertTrue(LaunchPlanner.plan(game(GraphicsApi.D3D12, GraphicsApi.VULKAN), phone).canStart)
        assertTrue(LaunchPlanner.plan(game(GraphicsApi.OPENGL), phone).canStart)
        assertTrue(LaunchPlanner.plan(game.copy(apis = setOf(GraphicsApi.DIRECTDRAW)), phone).canStart)
        // The DirectX 12 library is only there for 64-bit games.
        assertFalse(LaunchPlanner.plan(game.copy(apis = setOf(GraphicsApi.D3D12)), phone).canStart)
        assertFalse(LaunchPlanner.plan(game.copy(arch = CpuArch.ARM64), phone).canStart)
        // A program that only opens the game shows no graphics.
        val opener = LaunchPlanner.plan(game.copy(apis = emptySet(), isDotNet = true), phone)
        assertTrue(opener.canStart)
        assertEquals(listOf(PlanWarning.NEEDS_DOTNET, PlanWarning.UNKNOWN_GRAPHICS), opener.warnings)
        val mali = GpuInfo.parse("name=Mali-G715\nvendor=5045\ntype=1\napi=1.3.128\nrobustness2=1\n")!!
        assertFalse(LaunchPlanner.plan(game, phone.copy(gpu = mali)).canStart)
    }
}
