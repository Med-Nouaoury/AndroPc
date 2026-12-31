package com.andropc.app

import com.andropc.app.engine.ScreenMode
import com.andropc.app.play.AutoSetting
import com.andropc.app.play.Bar
import com.andropc.app.play.Controls
import com.andropc.app.play.Driver
import com.andropc.app.play.GraphicsCard
import com.andropc.app.play.Layer
import com.andropc.app.play.MovedMemory
import com.andropc.app.play.PictureShape
import com.andropc.app.play.PlayOptions
import com.andropc.app.play.SessionSpeed
import com.andropc.app.play.SoundDelay
import com.andropc.app.play.Shading
import com.andropc.app.play.Tiles
import com.andropc.app.play.Translation
import com.andropc.app.play.TranslationDetails
import com.andropc.app.play.Translator
import com.andropc.app.play.WindowsVersion
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class PlayOptionsTest {
    private val changed = PlayOptions(
        rows = 720, sharp = true, steady = false, smooth = false, shape = PictureShape.CLASSIC, speedLimit = 40, textureFilter = 0, textureBias = -5, halfPrecision = true,
        tiles = Tiles.NEVER, shading = Shading.QUARTER, quickReaction = true, card = GraphicsCard.NVIDIA, videoMemory = 1024, largestTexture = 512,
        pcMemory = 6144, movedMemory = MovedMemory.STRONG, memoryAtOnce = true, makeRoom = false, chipTimes = true, driver = Driver.OWN, layer = Layer.OPENGL, shaderThreads = 3,
        windows = WindowsVersion.WINDOWS_7, translator = Translator.OLDER, cores = 4, translation = Translation.OWN,
        details = TranslationDetails(3, 0, 1, quickReturns = false, exactRounding = true, exactNan = true, doublePrecision = true),
        volume = 35, soundDelay = SoundDelay.LONG, controls = Controls.KEYBOARD, buttonSize = 85, buttonOpacity = 50, mouseSpeed = 150,
        vibration = false, bar = Bar.NONE, extra = "BOX64_LOG=1\nA=b = c",
    )

    @Test
    fun comesBackAsSaved() {
        for (options in listOf(PlayOptions(), changed)) assertEquals(options, PlayOptions.fromJson(options.toJson()))
    }

    @Test
    fun replacesWhatItDoesNotKnow() {
        assertEquals(PlayOptions(), PlayOptions.fromJson("{"))
        assertEquals(PlayOptions(), PlayOptions.fromJson("{}"))
        val text = """{"rows":901,"shape":"ROUND","speedLimit":0,"volume":900,"buttonSize":5,"flags":9,"textureBias":-99,"bar":"SPEED"}"""
        assertEquals(PlayOptions(bar = Bar.SPEED), PlayOptions.fromJson(text))
    }

    /** DXVK tells games up to DirectX 9 of 4096 MB anyway, later ones only when asked to. */
    @Test
    fun usuallyRunsAsMeasured() {
        val environment = PlayOptions().environment()
        assertEquals(
            "d3d9.maxFrameRate = 60; dxgi.maxFrameRate = 60; d3d9.samplerAnisotropy = 16; dxvk.tilerMode = False; " +
                "dxvk.numCompilerThreads = 5; d3d9.maxAvailableMemory = 4096; dxgi.maxDeviceMemory = 4096",
            PlayOptions().graphicsConfig().joinToString("; "),
        )
        for ((cores, threads) in listOf(8 to 5, 10 to 6, 4 to 2, 1 to 2)) {
            assertTrue("dxvk.numCompilerThreads = $threads" in PlayOptions().graphicsConfig(cores = cores))
        }
        assertNull(environment["TU_AUTOTUNE_ALGO"])
        assertEquals(900, PlayOptions().rowsWith(emptySet()))
        assertEquals("60", environment["VKD3D_FRAME_RATE"])
        val box64 = mapOf("CALLRET" to "1", "STRONGMEM" to "0", "SAFEFLAGS" to "1", "BIGBLOCK" to "2", "FASTNAN" to "1", "FASTROUND" to "1", "X87DOUBLE" to "0")
        assertEquals(box64, environment.filterKeys { it.startsWith("BOX64_") }.mapKeys { it.key.removePrefix("BOX64_DYNAREC_") })
    }

    /** Until 0.7.0 the usual values were written down like chosen ones. */
    @Test
    fun readsOlderSettings() {
        assertEquals(PlayOptions(volume = 50), PlayOptions.fromJson("""{"rows":900,"videoMemory":4096,"volume":50}"""))
        assertEquals(PlayOptions(rows = 720, videoMemory = 2048), PlayOptions.fromJson("""{"rows":720,"videoMemory":2048}"""))
        assertEquals(PlayOptions(), PlayOptions.fromJson("""{"textureFilter":16}"""))
        // Up to 0.9.11 the driver was a switch.
        assertEquals(PlayOptions(driver = Driver.OLDER), PlayOptions.fromJson("""{"olderDriver":true}"""))
        assertEquals(PlayOptions(), PlayOptions.fromJson("""{"olderDriver":false}"""))
        assertEquals(PlayOptions(), PlayOptions.fromJson("""{"pcMemory":5000,"cores":-1,"shaderThreads":99,"windows":"WINDOWS_95"}"""))
        assertEquals(PlayOptions(textureFilter = 4), PlayOptions.fromJson("""{"textureFilter":4}"""))
        for (options in listOf(PlayOptions(rows = 900), PlayOptions(videoMemory = 4096), PlayOptions(textureFilter = 16))) assertEquals(options, PlayOptions.fromJson(options.toJson()))
    }

    @Test
    fun tellsNewerGamesWhatThePhoneCanSpare() {
        fun told(memory: Long, options: PlayOptions = PlayOptions()) =
            options.graphicsConfig(memory).single { it.startsWith("dxgi.maxDeviceMemory = ") }.substringAfter("= ").toInt()
        // What phones with 6, 8, 12 and 16 GB report.
        assertEquals(listOf(1024, 2048, 3072, 4096), listOf(5_700_000_000, 7_600_000_000, 11_900_000_000, 15_900_000_000).map { told(it) })
        assertEquals(1024, told(15_900_000_000, PlayOptions(videoMemory = 1024)))
        // Less after Android closed the game, unless the player has chosen.
        fun after(setting: AutoSetting, options: PlayOptions = PlayOptions()) = options.graphicsConfig(11_900_000_000, auto = setOf(setting)).single { it.startsWith("dxgi.maxDeviceMemory = ") }
        assertEquals("dxgi.maxDeviceMemory = 2560", after(AutoSetting.LESS_MEMORY))
        assertEquals("dxgi.maxDeviceMemory = 2048", after(AutoSetting.LEAST_MEMORY))
        val least = setOf(AutoSetting.LEAST_MEMORY)
        assertTrue("dxgi.maxSharedMemory = 4096" in PlayOptions().graphicsConfig(11_900_000_000, auto = least))
        assertEquals(8192, PlayOptions.toldMemory(11_900_000_000, least))
        assertEquals("a game that was never closed", null, PlayOptions.toldMemory(11_900_000_000, setOf(AutoSetting.LESS_MEMORY)))
        assertEquals("never more than there is", null, PlayOptions.toldMemory(7_900_000_000, least))
        assertEquals("a phone with plenty", null, PlayOptions.toldMemory(16_500_000_000, least))
        assertEquals("dxgi.maxDeviceMemory = 4096", after(AutoSetting.LEAST_MEMORY, PlayOptions(videoMemory = 4096)))
        for ((memory, frees) in listOf(7_600_000_000 to true, 11_900_000_000 to true, 15_900_000_000 to false)) {
            assertEquals(frees, "dxvk.trackPipelineLifetime = True" in PlayOptions().graphicsConfig(memory))
        }
    }

    /** The phone of the tests has 11,084 MB for Linux. */
    @Test
    fun keepsDirectX12WithinThePhonesMemory() {
        val phone = 11_084L * 1_048_576
        fun memory(vararg auto: AutoSetting, options: PlayOptions = PlayOptions(), of: Long = phone, leavesOut: Boolean = true) = options.graphicsMemory(of, auto.toSet(), leavesOut)
        assertEquals(mapOf("PLAYCREST_FEWER" to "1", "PLAYCREST_CEILING" to "2484"), memory())
        assertEquals(mapOf("PLAYCREST_FEWER" to "1", "PLAYCREST_TEXTURES" to "1024", "PLAYCREST_CEILING" to "2484"), memory(AutoSetting.HEAVY_GAME))
        assertEquals(mapOf("PLAYCREST_FEWER" to "1", "PLAYCREST_TEXTURES" to "1024", "PLAYCREST_CEILING" to "2070"), memory(AutoSetting.HEAVY_GAME, AutoSetting.LESS_MEMORY))
        assertEquals(mapOf("PLAYCREST_FEWER" to "1", "PLAYCREST_TEXTURES" to "512", "PLAYCREST_CEILING" to "1656"), memory(AutoSetting.HEAVY_GAME, AutoSetting.LESS_MEMORY, AutoSetting.LEAST_MEMORY))
        assertEquals("a small phone", "1024", memory(of = 7_600_000_000)["PLAYCREST_CEILING"])
        assertEquals("a phone with plenty", mapOf("PLAYCREST_FEWER" to "1"), memory(AutoSetting.HEAVY_GAME, of = 16_500_000_000))
        assertEquals("another driver", emptyMap<String, String>(), memory(AutoSetting.LEAST_MEMORY, leavesOut = false))
        // What the player chose is neither made larger nor smaller.
        assertEquals(mapOf("PLAYCREST_FEWER" to "1", "PLAYCREST_TEXTURES" to "256"), memory(AutoSetting.LEAST_MEMORY, options = PlayOptions(largestTexture = 256)))
        assertEquals(mapOf("PLAYCREST_FEWER" to "1"), memory(AutoSetting.LEAST_MEMORY, options = PlayOptions(largestTexture = PlayOptions.WHOLE_TEXTURES)))
    }

    @Test
    fun followsThePlayersOwnSettings() {
        val least = setOf(AutoSetting.LEAST_MEMORY)
        assertEquals(12288, PlayOptions(pcMemory = 12288).toldMemoryWith(11_600_000_000, least))
        assertEquals(8192, PlayOptions().toldMemoryWith(11_600_000_000, least))
        assertTrue("dxgi.maxSharedMemory = 2048" in PlayOptions(pcMemory = 4096).graphicsConfig(11_600_000_000))
        assertTrue("dxvk.numCompilerThreads = 1" in PlayOptions(shaderThreads = 1).graphicsConfig())
        // What the app has learned has no word where the player has one.
        assertEquals(listOf(true, false), listOf(PlayOptions(), PlayOptions(driver = Driver.OWN)).map { AutoSetting.OTHER_DRIVER.worksWith(it) })
        assertEquals(listOf(true, false), listOf(PlayOptions(), PlayOptions(layer = Layer.VULKAN)).map { AutoSetting.OTHER_LAYER.worksWith(it) })
        assertEquals(listOf(true, false), listOf(PlayOptions(), PlayOptions(translator = Translator.NEWER)).map { AutoSetting.OTHER_TRANSLATOR.worksWith(it) })
    }

    @Test
    fun drawsFewerPixelsOnlyWhileThePlayerHasNotChosen() {
        val slow = setOf(AutoSetting.FEWER_PIXELS)
        assertEquals(ScreenMode(1560, 720, 120), PlayOptions().screenMode(3120, 1440, 120, slow))
        assertEquals(ScreenMode(1950, 900, 120), PlayOptions(rows = 900).screenMode(3120, 1440, 120, slow))
        assertEquals(listOf(true, false, false, true), listOf(PlayOptions().sharpWith(slow), PlayOptions().sharpWith(emptySet()), PlayOptions(rows = 900).sharpWith(slow), PlayOptions(rows = 900, sharp = true).sharpWith(slow)))
    }

    @Test
    fun passesEveryChangeOn() {
        val environment = changed.environment()
        assertEquals(
            "d3d9.maxFrameRate = 40; dxgi.maxFrameRate = 40; d3d9.samplerLodBias = -0.5; d3d11.samplerLodBias = -0.5; " +
                "d3d9.useFP16 = True; dxvk.tilerMode = False; d3d9.maxFrameLatency = 1; dxgi.maxFrameLatency = 1; " +
                "dxvk.numCompilerThreads = 3; d3d9.maxAvailableMemory = 1024; dxgi.maxDeviceMemory = 1024; dxgi.maxSharedMemory = 3072; d3d11.maxTextureSize = 512; d3d9.customVendorId = 10de; dxgi.customVendorId = 10de; " +
                "d3d9.customDeviceId = 1c03; dxgi.customDeviceId = 1c03; " +
                "d3d9.customDeviceDesc = \"NVIDIA GeForce GTX 1060 6GB\"; dxgi.customDeviceDesc = \"NVIDIA GeForce GTX 1060 6GB\"",
            changed.graphicsConfig().joinToString("; "),
        )
        assertEquals("prefer_sysmem", environment["TU_AUTOTUNE_ALGO"])
        assertEquals("3", environment["BOX64_DYNAREC_STRONGMEM"])
        assertEquals("0", environment["BOX64_DYNAREC_CALLRET"])
        assertEquals("0", environment["BOX64_DYNAREC_FASTNAN"])
        assertEquals("35", environment["ANDROPC_VOLUME"])
        assertEquals("60", environment["ANDROPC_SOUND_DELAY"])
        assertEquals("1", environment["BOX64_LOG"])
        assertEquals("b = c", environment["A"])
    }

    /** The translator of 64-bit programs has other names for the same choices. */
    @Test
    fun setsBothTranslators() {
        fun fex(translation: Translation) = PlayOptions(translation = translation).environment()
            .filterKeys { it.startsWith("FEX_") }.mapKeys { it.key.removePrefix("FEX_") }
        fun expected(order: Int, largeOrder: Int, blocks: Int, shortNumbers: Int) = mapOf(
            "TSOENABLED" to "$order", "VECTORTSOENABLED" to "$largeOrder", "MEMCPYSETTSOENABLED" to "$largeOrder",
            "MULTIBLOCK" to "$blocks", "X87REDUCEDPRECISION" to "$shortNumbers",
        )
        assertEquals(expected(1, 1, 0, 0), fex(Translation.SAFE))
        assertEquals(expected(1, 0, 1, 1), fex(Translation.BALANCED))
        assertEquals(expected(0, 0, 1, 1), fex(Translation.FAST))
    }

    /** Only while the player has not chosen, and never fewer rows than without it. */
    @Test
    fun looksLikeAPcToAGameThatRefused() {
        val refused = setOf(AutoSetting.PC_SCREEN, AutoSetting.PC_CARD)
        fun card(options: PlayOptions) = options.graphicsConfig(auto = refused).filter { it.startsWith("dxgi.custom") }.map { it.substringAfter("= ") }
        assertEquals(listOf("1002", "67df", "\"AMD Radeon RX 580\""), card(PlayOptions()))
        assertEquals("10de", card(PlayOptions(card = GraphicsCard.NVIDIA)).first())
        assertEquals(listOf(720, 720, 900), listOf(setOf(AutoSetting.HEAVY_GAME), setOf(AutoSetting.SMALL_CHIP), emptySet()).map { PlayOptions().rowsWith(it + refused) })
        assertEquals(600, PlayOptions(rows = 600).rowsWith(refused))
    }

    @Test
    fun drawsInTilesOnlyWhenAsked() {
        val options = PlayOptions(tiles = Tiles.ALWAYS, textureFilter = 8)
        assertEquals("prefer_gmem", options.environment()["TU_AUTOTUNE_ALGO"])
        val lines = options.graphicsConfig()
        assertTrue(lines.containsAll(listOf("dxvk.tilerMode = True", "d3d9.samplerAnisotropy = 8", "d3d11.samplerAnisotropy = 8")))
    }

    @Test
    fun shadesLessOnlyWhenAskedOrWhileItRuns() {
        fun shadings(steady: Boolean) = Shading.entries.map { PlayOptions(shading = it, steady = steady).environment()["ANDROPC_SHADING"] }
        assertEquals(listOf("live", "2x1", "2x2"), shadings(steady = true))
        assertEquals(listOf(null, "2x1", "2x2"), shadings(steady = false))
    }

    @Test
    fun saysWhichExtraLinesAreWrong() {
        assertEquals(listOf("two words=1", "=x", "alone"), PlayOptions.wrongExtra("A=1\n\ntwo words=1\n# note\n=x\nalone\nB_2 = "))
        assertEquals("0", PlayOptions(extra = "BOX64_DYNAREC_CALLRET=0").environment()["BOX64_DYNAREC_CALLRET"])
    }

    @Test
    fun givesEveryShape() {
        fun mode(options: PlayOptions, long: Int = 3120, short: Int = 1440) = options.screenMode(long, short, 120)
        assertEquals(ScreenMode(1950, 900, 120), mode(PlayOptions()))
        assertEquals(ScreenMode(1600, 900, 120), mode(PlayOptions(shape = PictureShape.WIDE)))
        assertEquals(ScreenMode(1200, 900, 120), mode(PlayOptions(shape = PictureShape.CLASSIC)))
        // Never more rows than the phone has.
        assertEquals(ScreenMode(960, 720, 120), mode(PlayOptions(shape = PictureShape.CLASSIC), 1600, 720))
        for (rows in PlayOptions.ROWS) for (shape in PictureShape.entries) {
            val size = mode(PlayOptions(rows = rows, shape = shape))
            assertEquals("$size", rows, size.height)
            assertEquals("$size", 0, size.width % 2)
        }
    }

    @Test
    fun showsEveryPictureEquallyLong() {
        assertEquals(listOf(60, 120, 60, 90, 120), PlayOptions.SPEED_LIMITS.map { PlayOptions(speedLimit = it, smooth = false).screenHertz() })
        // Room for one more picture between every two.
        assertEquals(listOf(60, 120, 120, 120, 120), PlayOptions.SPEED_LIMITS.map { PlayOptions(speedLimit = it).screenHertz() })
        assertEquals(60, PlayOptions().screenHertz(hold = 30))
        // 40 pictures for three changes each. A made one between them could not be in the middle.
        assertEquals(120, PlayOptions().screenHertz(hold = 40))
        assertEquals(listOf(true, false, false), listOf(40, 30, 0).map { PlayOptions().unevenWithMore(it) })
        assertEquals(60, PlayOptions(speedLimit = 30).screenHertz(hold = 40))
    }

    @Test
    fun countsOnlySecondsWithPictures() {
        val speed = SessionSpeed()
        assertNull(speed.average)
        listOf(0, 60, 50, 0, 41).forEach(speed::add)
        assertEquals(listOf(3, 50, 41), listOf(speed.seconds, speed.average, speed.steady))
        // One slow second in ten does not count, two do.
        repeat(16) { speed.add(60) }
        speed.add(12)
        assertEquals(50, speed.steady)
        speed.add(12)
        assertEquals(41, speed.steady)
    }

    /** Only after Android closed the game, and in steps that follow the size of the picture. The player's choice comes first. */
    @Test
    fun leavesOutLargeTexturesWhenMemoryRanOut() {
        fun limit(auto: Set<AutoSetting>, options: PlayOptions = PlayOptions()) =
            options.graphicsConfig(auto = auto).find { it.startsWith("d3d11.maxTextureSize = ") }?.substringAfter("= ")?.toInt()
        assertEquals(null, limit(emptySet()))
        assertEquals(2048, limit(setOf(AutoSetting.SMALLER_TEXTURES)))
        assertEquals(1024, limit(setOf(AutoSetting.SMALLER_TEXTURES, AutoSetting.HEAVY_GAME)))
        assertEquals(1024, limit(setOf(AutoSetting.SMALLER_TEXTURES), PlayOptions(rows = 600)))
        val phone = PlayOptions().graphicsConfig(11_600_000_000, auto = setOf(AutoSetting.HEAVY_GAME))
        assertTrue("$phone", "d3d11.maxTextureSize = 1024" in phone)
        assertEquals(null, limit(setOf(AutoSetting.HEAVY_GAME)))
        assertEquals(512, limit(setOf(AutoSetting.SMALLEST_TEXTURES), PlayOptions(rows = 600)))
        assertEquals(null, limit(setOf(AutoSetting.SMALLEST_TEXTURES), PlayOptions(largestTexture = PlayOptions.WHOLE_TEXTURES)))
        assertEquals(2048, limit(setOf(AutoSetting.SMALLEST_TEXTURES), PlayOptions(largestTexture = 2048)))
    }
}
