package com.andropc.app

import com.andropc.app.plan.LogFindings
import com.andropc.app.plan.LogReader
import com.andropc.app.plan.Problem
import org.junit.Assert.assertEquals
import org.junit.Test

/** The lines are as Wine 11.16, DXVK 3.2.1 and VKD3D-Proton 3.2 write them. */
class LogReaderTest {
    private val start = """
        24290.908:0020:0024:trace:loaddll:build_module Loaded L"G:\\Game\\Launcher.exe" at 0000000140000000: native
        24291.078:00d8:00dc:trace:loaddll:build_module Loaded L"G:\\Game\\Game.exe" at 0000000140000000: native
        24292.214:0174:0178:trace:loaddll:build_module Loaded L"G:\\Game\\crashpad_handler.exe" at 0000000140000000: native
        err:   DXGI: Failed to parse display metadata + colorimetry info, using blank.
        err:   readMonitorEdidFromKey: Failed to get EDID reg key size
        info:  OpenVR: could not open registry key, status 2
    """.trimIndent() + "\n"

    private fun read(vararg lines: String) = LogReader.read(start + lines.joinToString("\n"))

    @Test
    fun saysNothingAboutGoodEnds() {
        assertEquals(LogFindings(null, null), read())
        assertEquals(LogFindings(null, "Save before you go?"), read("""1.0:00d8:00dc:trace:msgbox:MSGBOX_OnInit L"Save before you go?""""))
        // Something optional was not there, and the game went on.
        assertEquals(null, read("""1.0:00d8:00dc:err:module:import_dll Library nvapi.dll (which is needed by L"G:\\Game\\extra.dll") not found""").problem)
        // A helper that watches the game crashed, not the game.
        assertEquals(null, read("1.0:0174:0178:err:seh:NtRaiseException Unhandled exception code c0000005 flags 0 addr 0x7fffbf5bb8").problem)
        assertEquals(null, read("""1.0:0274:0278:trace:loaddll:build_module Loaded L"G:\\Game\\crs-handler.exe" at 0000000140000000: native""", "1.0:0274:0278:err:seh:NtRaiseException Unhandled exception code c0000005 flags 0 addr 0x7fffbf5bb8").problem)
    }

    @Test
    fun namesWhatCrashed() {
        val expected = Problem.Crash("Game.exe")
        assertEquals(expected, read("1.0:00d8:00f0:err:seh:NtRaiseException Unhandled exception code c000001d flags 0 addr 0x7fffbf5bb8").problem)
        assertEquals(expected, read("wine: Unhandled page fault on write access to 03BD0FF8 at address 7A71B600 (thread 00dc), starting debugger...").problem)
        assertEquals(Problem.Crash(null), read("wine: Unhandled stack overflow (thread 0999), starting debugger...").problem)
        // It gave up by itself, or two of its threads wait for each other for ever.
        assertEquals(expected, read("wine: Assertion failed at address 000000014000A1B0 (thread 00dc), starting debugger...").problem)
        assertEquals(expected, read("wine: Critical section 0000000140A0B0C0 wait failed at address 00006FFFFF0A1B2C (thread 00dc), starting debugger...").problem)
        val told = read(
            """22678.970:00d8:020c:trace:msgbox:MSGBOX_OnInit L"The game exited unexpectedly.\n\nError Code: ACCESS_VIOLATION (C0000005)\nIt\2019s over"""",
        )
        assertEquals(LogFindings(expected, "The game exited unexpectedly. Error Code: ACCESS_VIOLATION (C0000005) It’s over"), told)
    }

    @Test
    fun findsWhatIsMissing() {
        assertEquals(
            Problem.MissingLibraries(setOf("physxloader.dll", "openal32.dll")),
            read(
                """1.0:00d8:00dc:err:module:import_dll Library PhysXLoader.dll (which is needed by L"G:\\Game\\Game.exe") not found""",
                """1.0:00d8:00dc:err:module:import_dll Library OpenAL32.dll (which is needed by L"G:\\Game\\Game.exe") not found""",
                """1.0:00d8:00dc:err:module:loader_init Importing dlls for L"G:\\Game\\Game.exe" failed, status c0000135""",
            ).problem,
        )
        assertEquals(
            Problem.MissingFunction("d3dcompiler_47.dll.D3DLoadModule"),
            read(
                "wine: Call from 7BC4F2A0 to unimplemented function d3dcompiler_47.dll.D3DLoadModule, aborting",
                "wine: Unimplemented function d3dcompiler_47.dll.D3DLoadModule called at address 7BC4F2A0 (thread 00dc), starting debugger...",
            ).problem,
        )
    }

    /** The words of a real game. A small program beside it had crashed before, and the game went on without it. */
    @Test
    fun hearsWhenAGameRefuses() {
        fun box(text: String) = """5.0:00d8:00dc:trace:msgbox:MSGBOX_OnInit L"$text"..."""
        val beside = arrayOf(
            """1.0:016c:0170:trace:loaddll:build_module Loaded L"G:\\Game\\crs-video.exe" at 0000000140000000: native""",
            "2.0:016c:0170:err:seh:NtRaiseException Unhandled exception code c0000409 flags 1 addr 0x1400c0075",
        )
        assertEquals(null, read(*beside).problem)
        assertEquals(Problem.Refused, read(*beside, box("No installed graphics card has been detected on this PC.")).problem)
        for (text in listOf("Votre carte graphique ne convient pas", "Keine passende Grafikkarte", "Requiere DirectX 12", "The minimum resolution is 1280x720", "Not enough VRAM"))
            assertEquals(text, Problem.Refused, read(box(text)).problem)
        for (text in listOf("Save before you go?", "Monitoring is off", "Steam is not running", "The name resolution failed", "CryptographicException"))
            assertEquals(text, null, read(box(text)).problem)
        // It went on after the first one, or a helper said it.
        assertEquals(null, read(box("Your graphics driver is old"), box("Save before you go?")).problem)
        assertEquals(null, read(beside[0], box("No graphics card").replace("00d8:00dc", "016c:0170")).problem)
        // Reasons that the app knows more about come first.
        assertEquals(Problem.Crash("Game.exe"), read(box("The graphics driver crashed")).problem)
        assertEquals(Problem.Crash("Game.exe"), read(box("Old video card"), "1.0:00d8:00f0:err:seh:NtRaiseException Unhandled exception code c000001d flags 0 addr 0x7fffbf5bb8").problem)
        assertEquals(Problem.NoGraphics(false), read("err:   DXVK: No adapters found. Please check your device filter settings", box("No graphics card")).problem)
        assertEquals(
            Problem.MissingLibraries(setOf("d3dx9_43.dll")),
            read("""1.0:00d8:00dc:err:module:import_dll Library d3dx9_43.dll (which is needed by L"G:\\Game\\Game.exe") not found""", box("Please install DirectX")).problem,
        )
    }

    @Test
    fun seesWhenNothingCanDraw() {
        assertEquals(Problem.NoGraphics(false), read("err:   DXVK: No adapters found. Please check your device filter settings").problem)
        assertEquals(Problem.NoGraphics(false), read("err:   Failed to initialize DXVK.", "wine: Unhandled page fault (thread 00dc), starting debugger...").problem)
        assertEquals(Problem.NoGraphics(true), read("1.0:00d8:00dc:err:vkd3d_create_device: Failed to create Vulkan device, vr -7.").problem)
    }
}
