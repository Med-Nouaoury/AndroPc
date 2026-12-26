// Checks gamepad.dll on a PC: padtest.exe FOLDER, where FOLDER holds xinput.dll.
// It needs C:\windows\andropc-gamepad only for the second half, so that part runs with a stand-in path.
#include <stdio.h>
#include <windows.h>
#include <xinput.h>

typedef DWORD(WINAPI *get_state)(DWORD, XINPUT_STATE *);
typedef DWORD(WINAPI *get_capabilities)(DWORD, DWORD, XINPUT_CAPABILITIES *);

int main(int count, char **names) {
    HMODULE library = LoadLibraryA(count > 1 ? names[1] : "xinput.dll");
    if (!library) return printf("not loaded: %lu\n", GetLastError()), 1;
    get_state state = (get_state)GetProcAddress(library, "XInputGetState");
    get_capabilities capabilities = (get_capabilities)GetProcAddress(library, "XInputGetCapabilities");
    if (!state || !capabilities || state != (get_state)GetProcAddress(library, (char *)2) || state != (get_state)GetProcAddress(library, (char *)100))
        return printf("names or numbers are wrong\n"), 1;
    XINPUT_STATE now;
    XINPUT_CAPABILITIES able;
    DWORD first = state(0, &now), other = state(1, &now), bad = state(4, &now);
    printf("state %lu, second pad %lu, bad number %lu, capabilities %lu\n", first, other, bad, capabilities(0, 0, &able));
    if (!first) printf("packet %lu buttons %04x triggers %u %u sticks %d %d %d %d\n", now.dwPacketNumber, now.Gamepad.wButtons,
                       now.Gamepad.bLeftTrigger, now.Gamepad.bRightTrigger, now.Gamepad.sThumbLX, now.Gamepad.sThumbLY,
                       now.Gamepad.sThumbRX, now.Gamepad.sThumbRY);
    return 0;
}
