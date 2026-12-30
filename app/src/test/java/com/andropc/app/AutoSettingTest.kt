package com.andropc.app

import com.andropc.app.device.GpuInfo
import com.andropc.app.library.GameEngine
import com.andropc.app.library.GameScan
import com.andropc.app.library.GraphicsApi
import com.andropc.app.pe.CpuArch
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.Controls
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.Translation
import com.andropc.app.play.TranslationDetails
import com.andropc.app.play.suitedTo
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Test

class AutoSettingTest {
    private fun scan(bytes: Long?, arch: CpuArch = CpuArch.X86_64, apis: Set<GraphicsApi> = setOf(GraphicsApi.D3D11)) =
        GameScan("g.exe", listOf("g.exe"), arch, apis, false, null, emptySet(), false, bytes)

    @Test
    fun startsHeavyGamesWithASmallerPicture() {
        val heavy = setOf(AutoSetting.HEAVY_GAME)
        for (apis in listOf(emptySet(), setOf(GraphicsApi.D3D12), setOf(GraphicsApi.VULKAN))) assertEquals(heavy, AutoSetting.of(scan(45_000_000_000, apis = apis)) - AutoSetting.FEW_SIZES)
        val light = listOf(scan(null), scan(9_400_000_000), scan(45_000_000_000, apis = setOf(GraphicsApi.D3D9)), scan(45_000_000_000, CpuArch.X86))
        for (scan in light) assertFalse(AutoSetting.HEAVY_GAME in AutoSetting.of(scan))
    }

    @Test
    fun knowsWhatCanSaveMemory() {
        fun ways(vararg apis: GraphicsApi, arch: CpuArch = CpuArch.X86_64) = AutoSetting.savingMemory(scan(null, arch, apis.toSet())).map { it.first }
        assertEquals(listOf(AutoSetting.SMALLER_TEXTURES), ways())
        assertEquals(listOf(AutoSetting.SMALLER_TEXTURES), ways(GraphicsApi.D3D11))
        assertEquals(listOf(AutoSetting.LESS_MEMORY), ways(GraphicsApi.D3D12))
        assertEquals(listOf(AutoSetting.SMALLER_TEXTURES, AutoSetting.LESS_MEMORY), ways(GraphicsApi.D3D11, GraphicsApi.D3D12))
        assertEquals(emptyList<AutoSetting>(), ways(GraphicsApi.VULKAN))
        assertEquals(emptyList<AutoSetting>(), ways(GraphicsApi.D3D11, arch = CpuArch.X86))
    }

    @Test
    fun suitsThePictureToThePhone() {
        fun rows(name: String, bytes: Long? = null): Int {
            val gpu = GpuInfo.parse("name=$name\nvendor=20803\ntype=1\napi=1.3.128\ndriver=Qualcomm\nbc=1\ngeometry=1\nclipDistance=1\ntransformFeedback=1\nrobustness2=1\n")
            return PlayOptions().rowsWith(AutoSetting.of(scan(bytes), gpu))
        }
        for (name in listOf("Adreno (TM) 740", "Turnip Adreno (TM) 750", "Adreno (TM) 830", "Adreno X1-85")) assertEquals(name, 900, rows(name))
        for (name in listOf("Adreno (TM) 730", "Adreno (TM) 660", "Adreno (TM) 810")) assertEquals(name, 720, rows(name))
        assertEquals(600, rows("Adreno (TM) 750", 45_000_000_000))
        assertEquals(600, rows("Adreno (TM) 660", 45_000_000_000))
    }

    private fun of(engine: GameEngine?, arch: CpuArch = CpuArch.X86, dotNet: Boolean = false, apis: Set<GraphicsApi> = setOf(GraphicsApi.D3D11)) =
        AutoSetting.of(GameScan("g.exe", listOf("g.exe"), arch, apis, false, engine, emptySet(), dotNet))

    /** GTA IV and RDR 1 are opened by such programs and were measured with the usual options. */
    @Test
    fun leavesGamesWithoutKnownEngineAlone() {
        for (arch in CpuArch.entries) for (dotNet in listOf(false, true)) assertEquals(emptySet<AutoSetting>(), of(null, arch, dotNet))
        assertEquals(PlayOptions(), PlayOptions().suitedTo(emptySet()))
        assertEquals(PlayOptions().environment(), PlayOptions().environment(emptySet()))
    }

    /** GTA IV stores the third size of the list, whatever that is. Its launcher does not tell which DirectX it uses. */
    @Test
    fun keepsTheListShortForDirectX9() {
        val few = setOf(AutoSetting.FEW_SIZES)
        for (apis in listOf(emptySet(), setOf(GraphicsApi.D3D9), setOf(GraphicsApi.D3D9, GraphicsApi.DIRECTDRAW))) assertEquals(few, of(null, apis = apis))
        val others = listOf(GraphicsApi.DIRECTDRAW, GraphicsApi.D3D8, GraphicsApi.OPENGL, GraphicsApi.VULKAN, GraphicsApi.D3D12).map(::setOf)
        for (apis in others + listOf(setOf(GraphicsApi.D3D9, GraphicsApi.D3D11))) assertEquals(emptySet<AutoSetting>(), of(null, apis = apis))
    }

    @Test
    fun choosesByEngine() {
        assertEquals(setOf(AutoSetting.MADE_CODE), of(GameEngine.UNITY))
        assertEquals(emptySet<AutoSetting>(), of(GameEngine.UNITY, CpuArch.X86_64))
        assertEquals(setOf(AutoSetting.MADE_CODE), of(GameEngine.XNA, dotNet = true))
        assertEquals(emptySet<AutoSetting>(), of(GameEngine.UNREAL))
        assertEquals(setOf(AutoSetting.FLAT_PICTURES), of(GameEngine.GAME_MAKER))
        assertEquals(PlayOptions(textureFilter = 0, controls = Controls.KEYBOARD), PlayOptions().suitedTo(of(GameEngine.RPG_MAKER)))
        assertEquals(PlayOptions(textureFilter = 0, controls = Controls.TOUCH), PlayOptions().suitedTo(of(GameEngine.RENPY)))
    }

    @Test
    fun translatesMadeCodeWithMoreCare() {
        val auto = of(GameEngine.UNITY)
        val environment = PlayOptions().environment(auto)
        assertEquals("1", environment["BOX64_DYNAREC_STRONGMEM"])
        assertEquals("0", environment["BOX64_DYNAREC_BIGBLOCK"])
        val same = { all: Map<String, String> -> all.filterKeys { it.startsWith("BOX64_") && !it.endsWith("STRONGMEM") && !it.endsWith("BIGBLOCK") } }
        assertEquals(same(PlayOptions().environment()), same(environment))
    }

    @Test
    fun playersChoiceWins() {
        val everything = AutoSetting.entries.toSet()
        val chosen = PlayOptions(textureFilter = 4, controls = Controls.KEYBOARD, extra = "RENPY_RENDERER=gl2")
        assertEquals(chosen, chosen.suitedTo(everything))
        assertEquals("gl2", chosen.environment(everything)["RENPY_RENDERER"])
        assertEquals("angle2", PlayOptions().environment(everything)["RENPY_RENDERER"])
        assertFalse("RENPY_RENDERER" in PlayOptions().environment())
        val replaced = listOf(AutoSetting.FLAT_PICTURES, AutoSetting.TOUCH, AutoSetting.DIRECTX)
        assertEquals(replaced, AutoSetting.entries.filterNot { it.worksWith(chosen) })
        val suited = PlayOptions().suitedTo(of(GameEngine.RENPY))
        assertEquals(of(GameEngine.RENPY), of(GameEngine.RENPY).filter { it.worksWith(suited) }.toSet())
        for (translation in listOf(Translation.SAFE, Translation.FAST, Translation.OWN)) {
            val options = PlayOptions(translation = translation, details = TranslationDetails(2, 1, 1))
            assertEquals(options.environment(), options.environment(setOf(AutoSetting.MADE_CODE)))
        }
    }
}
