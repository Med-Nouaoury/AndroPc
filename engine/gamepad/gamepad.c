// Takes the place of XInput, the library that tells Windows games about Xbox controllers.
// The app writes the state of the controller on its screen into a small file, and this library
// maps the same file, so both see one piece of memory. See Gamepad.kt.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>

struct shared {
    volatile LONG connected;
    volatile DWORD packet;  // goes up with every change
    XINPUT_GAMEPAD state;
};
C_ASSERT(sizeof(struct shared) == 20);

static struct shared *volatile shared;
static volatile LONG next_try;

static struct shared *find(void) {
    if (shared) return shared;
    // Games ask in every picture, so a missing file is looked for only once per second.
    DWORD now = GetTickCount();
    LONG wanted = next_try;
    if (wanted && (LONG)(now - (DWORD)wanted) < 0) return NULL;
    if (InterlockedCompareExchange(&next_try, (LONG)((now + 1000) | 1), wanted) != wanted) return shared;
    HANDLE file = CreateFileW(L"C:\\windows\\andropc-gamepad", GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READWRITE, 0, sizeof(struct shared), NULL);
    CloseHandle(file);
    if (!mapping) return NULL;
    shared = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(struct shared));
    CloseHandle(mapping);
    return shared;
}

static struct shared *connected(DWORD user) {
    struct shared *pad = user == 0 ? find() : NULL;
    return pad && pad->connected ? pad : NULL;
}

DWORD WINAPI PadGetState(DWORD user, XINPUT_STATE *out) {
    if (user >= XUSER_MAX_COUNT || !out) return ERROR_BAD_ARGUMENTS;
    struct shared *pad = connected(user);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    // Read again when the app changed it in the meantime.
    for (int i = 0; i < 4; i++) {
        out->dwPacketNumber = pad->packet;
        MemoryBarrier();
        out->Gamepad = pad->state;
        MemoryBarrier();
        if (out->dwPacketNumber == pad->packet) break;
    }
    return ERROR_SUCCESS;
}

DWORD WINAPI PadSetState(DWORD user, XINPUT_VIBRATION *vibration) {
    if (user >= XUSER_MAX_COUNT || !vibration) return ERROR_BAD_ARGUMENTS;
    return connected(user) ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI PadGetCapabilities(DWORD user, DWORD flags, XINPUT_CAPABILITIES *out) {
    if (user >= XUSER_MAX_COUNT || !out || (flags && flags != XINPUT_FLAG_GAMEPAD)) return ERROR_BAD_ARGUMENTS;
    if (!connected(user)) return ERROR_DEVICE_NOT_CONNECTED;
    out->Type = XINPUT_DEVTYPE_GAMEPAD;
    out->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
    out->Flags = 0;
    out->Gamepad.wButtons = 0xF3FF;
    out->Gamepad.bLeftTrigger = out->Gamepad.bRightTrigger = 0xFF;
    out->Gamepad.sThumbLX = out->Gamepad.sThumbLY = out->Gamepad.sThumbRX = out->Gamepad.sThumbRY = -64;
    out->Vibration.wLeftMotorSpeed = out->Vibration.wRightMotorSpeed = 0xFF;
    return ERROR_SUCCESS;
}

void WINAPI PadEnable(BOOL enable) { (void)enable; }

DWORD WINAPI PadGetDSoundAudioDeviceGuids(DWORD user, GUID *render, GUID *capture) {
    static const GUID none = {0};
    if (user >= XUSER_MAX_COUNT || !render || !capture) return ERROR_BAD_ARGUMENTS;
    if (!connected(user)) return ERROR_DEVICE_NOT_CONNECTED;
    *render = *capture = none;
    return ERROR_SUCCESS;
}

DWORD WINAPI PadGetBatteryInformation(DWORD user, BYTE device, XINPUT_BATTERY_INFORMATION *out) {
    if (user >= XUSER_MAX_COUNT || !out) return ERROR_BAD_ARGUMENTS;
    if (!connected(user)) return ERROR_DEVICE_NOT_CONNECTED;
    out->BatteryType = device == BATTERY_DEVTYPE_GAMEPAD ? BATTERY_TYPE_WIRED : BATTERY_TYPE_DISCONNECTED;
    out->BatteryLevel = device == BATTERY_DEVTYPE_GAMEPAD ? BATTERY_LEVEL_FULL : BATTERY_LEVEL_EMPTY;
    return ERROR_SUCCESS;
}

DWORD WINAPI PadGetKeystroke(DWORD user, DWORD reserved, XINPUT_KEYSTROKE *out) {
    (void)reserved;
    if (!out || (user >= XUSER_MAX_COUNT && user != XUSER_INDEX_ANY)) return ERROR_BAD_ARGUMENTS;
    return connected(user == XUSER_INDEX_ANY ? 0 : user) ? ERROR_EMPTY : ERROR_DEVICE_NOT_CONNECTED;
}

DWORD WINAPI PadGetAudioDeviceIds(DWORD user, WCHAR *render, UINT *render_size, WCHAR *capture, UINT *capture_size) {
    if (user >= XUSER_MAX_COUNT) return ERROR_BAD_ARGUMENTS;
    if (!connected(user)) return ERROR_DEVICE_NOT_CONNECTED;
    if (render && render_size && *render_size) render[0] = 0;
    if (capture && capture_size && *capture_size) capture[0] = 0;
    if (render_size) *render_size = 0;
    if (capture_size) *capture_size = 0;
    return ERROR_SUCCESS;
}

BOOL WINAPI DllEntry(HINSTANCE self, DWORD reason, void *reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) DisableThreadLibraryCalls(self);
    return TRUE;
}
