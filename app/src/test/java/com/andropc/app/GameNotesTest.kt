package com.andropc.app

import com.andropc.app.play.AutoSetting
import com.andropc.app.play.ChipStops
import com.andropc.app.play.Complaints
import com.andropc.app.play.GameMessage
import com.andropc.app.play.LargeBuffers
import com.andropc.app.play.PlayOptions
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class GameNotesTest {
    /** Lines from recorded logs, and the one of engine/native/vkd3d.patch. */
    @Test
    fun keepsWhatMattersOnceAndWithoutNames() {
        Complaints.forget()
        val lines = listOf(
            "208025.605:0420:0424:info:vkd3d-proton:vkd3d_bindless_state_add_binding: Device supports VK_EXT_descriptor_buffer!",
            "208025.605:0420:0424:err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: raw, 256 MB, Turnip Adreno (TM) 750 reaches 128 MB.",
            "208026.605:0420:0424:err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: raw, 300 MB, Turnip Adreno (TM) 750 reaches 128 MB.",
            "info:  DXVK: v3.2.1",
            "err:   DxvkMemoryAllocator: Memory allocation failed",
            "err:   Failed to open C:\\users\\player\\My Games\\state.bin",
            "175323.710:0214:0218:err:ole:com_get_class_object class not registered",
            "175323.710:0214:0218:err:virtual:allocate_virtual_memory out of memory for allocation, base 0x7ffff0000000 size 00100000",
            "wine: Unhandled page fault on read access to 0000000000000000 at address 0x14001234 (thread 0218), starting debugger...",
            "wine: Assertion failed at address 0x14001234 (thread 0218), starting debugger...",
            "Playcrest: the graphics chip stopped",
        )
        lines.forEach(Complaints::read)
        val said = Complaints.take()
        assertEquals(
            listOf(
                "err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: raw, 256 MB, Turnip Adreno (TM) 750 reaches 128 MB.",
                "err: DxvkMemoryAllocator: Memory allocation failed",
                "err: Failed to open (file)",
                "err:virtual:allocate_virtual_memory out of memory for allocation, base (address) size 00100000",
                "wine: Unhandled page fault on read access to 0000000000000000 at address (address) (thread 0218), starting debugger...",
                "wine: Assertion failed at address (address) (thread 0218), starting debugger...",
                "Playcrest: the graphics chip stopped",
            ),
            said,
        )
        assertEquals(emptyList<String>(), Complaints.take())
        Complaints.forget()
    }

    /** Wine cuts long texts. The report has to say what a game waits for, also when nobody saw its window. */
    @Test
    fun tellsWhatAGameSays() {
        Complaints.forget()
        GameMessage.forget()
        val line = """256122.098:0020:0024:trace:msgbox:MSGBOX_OnInit L"No graphics card was found.\n\nSee G:\\Game\\readme.txt"..."""
        for (read in listOf(Complaints::read, GameMessage::read)) {
            read("256120.302:0020:0024:trace:loaddll:build_module Loaded L\"G:\\\\Game\\\\libxess.dll\" at 000000730B670000: native")
            read(line)
        }
        assertEquals("No graphics card was found. See G:\\Game\\readme.txt", GameMessage.text.value)
        assertEquals(listOf("the game says: No graphics card was found. See (file)"), Complaints.take())
        GameMessage.forget()
        assertEquals(null, GameMessage.text.value)
        Complaints.forget()
    }

    /** The line of windows_vulkan.cpp, and those of DXVK 3.2.1. */
    @Test
    fun noticesThatTheChipStopped() {
        for (line in listOf(
            "Playcrest: the graphics chip stopped",
            "err:   DxvkSubmissionQueue: Command submission failed: VK_ERROR_DEVICE_LOST",
            "err:   DxvkSubmissionQueue: Timeout occured, GPU likely hung.",
        )) {
            ChipStops.forget()
            ChipStops.read("info:  Found device: Turnip Adreno (TM) 750 (turnip Mesa driver 26.3.3)")
            assertFalse(ChipStops.seen)
            ChipStops.read(line)
            ChipStops.read("info:  something else")
            assertTrue(line, ChipStops.seen)
        }
        ChipStops.forget()
    }

    /** What repeats with other numbers counts once, and the reason for the end is told whatever came before. */
    @Test
    fun hasRoomForTheEnd() {
        Complaints.forget()
        repeat(500) { Complaints.read("err:   DxvkMemoryAllocator: Memory allocation failed, size $it, used ${it * 7}") }
        assertEquals(1, Complaints.take().size)
        val words = (0 until 500).map { n -> "err:   " + "${'a' + n / 26}${'a' + n % 26} ".repeat(100) }
        words.forEach(Complaints::read)
        words.forEach(Complaints::read)
        Complaints.read("wine: Unhandled page fault at the end")
        val many = Complaints.take()
        assertTrue("${many.size}", many.size == 99 && many.all { it.length <= 160 })
        val last = Complaints.take(end = true)
        assertEquals(10, last.size)
        assertEquals("wine: Unhandled page fault at the end", last.last())
        assertEquals(emptyList<String>(), Complaints.take(end = true))
        Complaints.forget()
    }

    @Test
    fun knowsWhichBuffersAreTooLarge() {
        LargeBuffers.forget()
        LargeBuffers.read("info:vkd3d-proton: something else")
        assertEquals(emptySet<AutoSetting>(), LargeBuffers.needs)
        LargeBuffers.read("1.2:0420:0424:err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: typed, 700 MB, Turnip Adreno (TM) 750 reaches 128 million elements.")
        assertEquals(setOf(AutoSetting.LARGE_LISTS), LargeBuffers.needs)
        LargeBuffers.read("1.2:0420:0424:err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: raw, 256 MB, Adreno X1-85 reaches 128 MB.")
        assertEquals(setOf(AutoSetting.LARGE_LISTS, AutoSetting.LARGE_BUFFERS), LargeBuffers.needs)
        val given = PlayOptions().environment(LargeBuffers.needs) - PlayOptions().environment().keys
        assertEquals(mapOf("tu_enable_texel_buffer_emulation" to "true", "tu_enable_ssbo_emulation" to "true"), given)
        LargeBuffers.forget()
        assertEquals(emptySet<AutoSetting>(), LargeBuffers.needs)
        // Nothing would be gained by starting again there.
        for (chip in listOf("Turnip Adreno (TM) 650", "Adreno (TM) 830", "Adreno (TM) 702", "NVIDIA GeForce GTX 1650")) {
            LargeBuffers.read("1.2:0420:0424:err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: raw, 256 MB, $chip reaches 128 MB.")
            assertEquals(chip, emptySet<AutoSetting>(), LargeBuffers.needs)
        }
        LargeBuffers.forget(canHelp = false)
        LargeBuffers.read("1.2:0420:0424:err:vkd3d-proton:playcrest_check_buffer_view: Playcrest buffers: raw, 256 MB, Turnip Adreno (TM) 750 reaches 128 MB.")
        assertEquals(emptySet<AutoSetting>(), LargeBuffers.needs)
        LargeBuffers.forget()
    }
}
