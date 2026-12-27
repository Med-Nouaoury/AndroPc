// Checks the controller library on a PC. build.bat makes a second library that looks for the controllers in
// the file pads.test of the current folder: padtest.exe LIBRARY PADTEST_LIBRARY
#include <stdio.h>
#include <windows.h>
#include <xinput.h>
#include "../../app/src/main/cpp/pads.h"

static DWORD(WINAPI *get_state)(DWORD, XINPUT_STATE *);
static DWORD(WINAPI *set_state)(DWORD, XINPUT_VIBRATION *);
static DWORD(WINAPI *get_capabilities)(DWORD, DWORD, XINPUT_CAPABILITIES *);
static DWORD(WINAPI *get_keystroke)(DWORD, DWORD, XINPUT_KEYSTROKE *);
static int failures;

static void check(const char *what, int ok) {
    printf("%s: %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

static void load(const char *path) {
    HMODULE library = LoadLibraryA(path);
    if (!library) printf("%s is not loaded: %lu\n", path, GetLastError()), exit(1);
    *(FARPROC *)&get_state = GetProcAddress(library, "XInputGetState");
    *(FARPROC *)&set_state = GetProcAddress(library, "XInputSetState");
    *(FARPROC *)&get_capabilities = GetProcAddress(library, "XInputGetCapabilities");
    *(FARPROC *)&get_keystroke = GetProcAddress(library, "XInputGetKeystroke");
    check("names and numbers", get_state && set_state && get_capabilities && get_keystroke && (FARPROC)get_state == GetProcAddress(library, (char *)2) &&
                                   (FARPROC)get_state == GetProcAddress(library, (char *)100));
}

static int key(WORD wanted, WORD flags) {
    XINPUT_KEYSTROKE got = {0};
    const DWORD answer = get_keystroke(XUSER_INDEX_ANY, 0, &got);
    return !answer && got.VirtualKey == wanted && got.Flags == flags;
}

int main(int count, char **names) {
    XINPUT_STATE now;
    XINPUT_CAPABILITIES able;
    XINPUT_KEYSTROKE stroke;
    if (count < 3) return 2;
    load(names[1]);
    check("no controller without the app", get_state(0, &now) == ERROR_DEVICE_NOT_CONNECTED && get_capabilities(0, 0, &able) == ERROR_DEVICE_NOT_CONNECTED);
    check("wrong number", get_state(4, &now) == ERROR_BAD_ARGUMENTS);

    HANDLE file = CreateFileW(L"pads.test", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    // Opened a second time below, which FILE_FLAG_DELETE_ON_CLOSE allows only with FILE_SHARE_DELETE.
    CloseHandle(file);
    file = CreateFileW(L"pads.test", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_ALWAYS, 0, NULL);
    HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READWRITE, 0, sizeof(struct pads), NULL);
    struct pads *pads = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof *pads);
    pads->pad[0].connected = pads->pad[2].connected = 1;
    load(names[2]);
    check("first and third", !get_state(0, &now) && get_state(1, &now) == ERROR_DEVICE_NOT_CONNECTED && !get_state(2, &now) && get_state(3, &now) == ERROR_DEVICE_NOT_CONNECTED);
    pads->pad[2].buttons = 0x1001;
    pads->pad[2].triggers[1] = 200;
    pads->pad[2].sticks[0] = -5;
    pads->pad[2].sticks[3] = 30000;
    pads->pad[2].packet = 7;
    check("state", !get_state(2, &now) && now.dwPacketNumber == 7 && now.Gamepad.wButtons == 0x1001 && now.Gamepad.bLeftTrigger == 0 && now.Gamepad.bRightTrigger == 200 &&
                       now.Gamepad.sThumbLX == -5 && now.Gamepad.sThumbLY == 0 && now.Gamepad.sThumbRX == 0 && now.Gamepad.sThumbRY == 30000);
    XINPUT_VIBRATION shake = {1000, 65535};
    check("vibration", !set_state(2, &shake) && pads->pad[2].rumble[0] == 1000 && pads->pad[2].rumble[1] == 65535 && !pads->pad[0].rumble[0] &&
                           set_state(1, &shake) == ERROR_DEVICE_NOT_CONNECTED);
    check("keys go down", key(VK_PAD_DPAD_UP, XINPUT_KEYSTROKE_KEYDOWN) && key(VK_PAD_A, XINPUT_KEYSTROKE_KEYDOWN) && key(VK_PAD_RTRIGGER, XINPUT_KEYSTROKE_KEYDOWN) &&
                              key(VK_PAD_RTHUMB_UP, XINPUT_KEYSTROKE_KEYDOWN));
    check("each once", get_keystroke(XUSER_INDEX_ANY, 0, &stroke) == ERROR_EMPTY);
    pads->pad[2].buttons = 1;
    check("and up", key(VK_PAD_A, XINPUT_KEYSTROKE_KEYUP) && get_keystroke(2, 0, &stroke) == ERROR_EMPTY && get_keystroke(1, 0, &stroke) == ERROR_DEVICE_NOT_CONNECTED);
    UnmapViewOfFile(pads);
    CloseHandle(mapping);
    CloseHandle(file);
    printf("%d failures\n", failures);
    return failures;
}
