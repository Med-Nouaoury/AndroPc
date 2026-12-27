package com.andropc.app

import com.andropc.app.library.GameEngine
import com.andropc.app.library.GameScan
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
    private fun of(engine: GameEngine?, arch: CpuArch = CpuArch.X86, dotNet: Boolean = false) =
        AutoSetting.of(GameScan("g.exe", listOf("g.exe"), arch, emptySet(), false, engine, emptySet(), dotNet))

    /** GTA IV and RDR 1 are opened by such programs and were measured with the usual options. */
    @Test
    fun leavesGamesWithoutKnownEngineAlone() {
        for (arch in CpuArch.entries) for (dotNet in listOf(false, true)) assertEquals(emptySet<AutoSetting>(), of(null, arch, dotNet))
        assertEquals(PlayOptions(), PlayOptions().suitedTo(emptySet()))
        assertEquals(PlayOptions().environment(), PlayOptions().environment(emptySet()))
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
