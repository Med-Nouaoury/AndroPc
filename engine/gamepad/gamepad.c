// Takes the place of XInput, the library that tells Windows games about Xbox controllers.
// The app writes the state of its controllers into a small file, and this library maps the same file, so both see
// one piece of memory. See pads.h and Gamepad.kt. Games that do not ask XInput are served by engine/winebus.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <xinput.h>
#include "../../app/src/main/cpp/pads.h"

#ifndef PADS_FILE
#define PADS_FILE L"C:\\windows\\andropc-gamepad"
#endif

C_ASSERT(sizeof(struct pads) == 132);
C_ASSERT(sizeof(XINPUT_GAMEPAD) == 12);

static struct pads *volatile shared;
static volatile LONG next_try;

static struct pads *find(void) {
    if (shared) return shared;
    // Games ask in every picture, so a missing file is looked for only once per second.
    DWORD now = GetTickCount();
    LONG wanted = next_try;
    if (wanted && (LONG)(now - (DWORD)wanted) < 0) return NULL;
    if (InterlockedCompareExchange(&next_try, (LONG)((now + 1000) | 1), wanted) != wanted) return shared;
    HANDLE file = CreateFileW(PADS_FILE, GENERIC_READ | GENERIC_WRITE,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    HANDLE mapping = CreateFileMappingW(file, NULL, PAGE_READWRITE, 0, sizeof(struct pads), NULL);
    CloseHandle(file);
    if (!mapping) return NULL;
    shared = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(struct pads));
    CloseHandle(mapping);
    return shared;
}

static struct pad *connected(DWORD user) {
    struct pads *pads = user < PADS ? find() : NULL;
    return pads && pads->pad[user].connected ? &pads->pad[user] : NULL;
}

static void read_pad(const struct pad *pad, XINPUT_STATE *out) {
    // Again when the app changed it in the meantime.
    for (int i = 0; i < 4; i++) {
        out->dwPacketNumber = pad->packet;
        MemoryBarrier();
        out->Gamepad.wButtons = pad->buttons;
        out->Gamepad.bLeftTrigger = pad->triggers[0];
        out->Gamepad.bRightTrigger = pad->triggers[1];
        out->Gamepad.sThumbLX = pad->sticks[0];
        out->Gamepad.sThumbLY = pad->sticks[1];
        out->Gamepad.sThumbRX = pad->sticks[2];
        out->Gamepad.sThumbRY = pad->sticks[3];
        MemoryBarrier();
        if (out->dwPacketNumber == pad->packet) break;
    }
}

DWORD WINAPI PadGetState(DWORD user, XINPUT_STATE *out) {
    if (user >= XUSER_MAX_COUNT || !out) return ERROR_BAD_ARGUMENTS;
    struct pad *pad = connected(user);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    read_pad(pad, out);
    return ERROR_SUCCESS;
}

DWORD WINAPI PadSetState(DWORD user, XINPUT_VIBRATION *vibration) {
    if (user >= XUSER_MAX_COUNT || !vibration) return ERROR_BAD_ARGUMENTS;
    struct pad *pad = connected(user);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    pad->rumble[0] = vibration->wLeftMotorSpeed;
    pad->rumble[1] = vibration->wRightMotorSpeed;
    return ERROR_SUCCESS;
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

// The keys that menus know a controller by, in the order of the bits in keys_of.
static const WORD KEYS[] = {
    VK_PAD_DPAD_UP, VK_PAD_DPAD_DOWN, VK_PAD_DPAD_LEFT, VK_PAD_DPAD_RIGHT, VK_PAD_START, VK_PAD_BACK, VK_PAD_LTHUMB_PRESS, VK_PAD_RTHUMB_PRESS,
    VK_PAD_LSHOULDER, VK_PAD_RSHOULDER, 0, 0, VK_PAD_A, VK_PAD_B, VK_PAD_X, VK_PAD_Y, VK_PAD_LTRIGGER, VK_PAD_RTRIGGER,
    VK_PAD_LTHUMB_UP, VK_PAD_LTHUMB_DOWN, VK_PAD_LTHUMB_LEFT, VK_PAD_LTHUMB_RIGHT,
    VK_PAD_RTHUMB_UP, VK_PAD_RTHUMB_DOWN, VK_PAD_RTHUMB_LEFT, VK_PAD_RTHUMB_RIGHT,
};

static DWORD directions(SHORT x, SHORT y) {
    const int enough = 16000;
    return (y > enough) | (y < -enough) << 1 | (x < -enough) << 2 | (x > enough) << 3;
}

static DWORD keys_of(const XINPUT_GAMEPAD *pad) {
    return (pad->wButtons & 0xF3FF) | (pad->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) << 16 | (pad->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) << 17 |
           directions(pad->sThumbLX, pad->sThumbLY) << 18 | directions(pad->sThumbRX, pad->sThumbRY) << 22;
}

static volatile LONG told[PADS];  // the keys that the game knows to be down

static DWORD keystroke(DWORD user, XINPUT_KEYSTROKE *out) {
    struct pad *pad = connected(user);
    if (!pad) return ERROR_DEVICE_NOT_CONNECTED;
    XINPUT_STATE state;
    read_pad(pad, &state);
    const LONG before = told[user];
    const DWORD now = keys_of(&state.Gamepad), changed = now ^ (DWORD)before;
    for (int i = 0; i < (int)ARRAYSIZE(KEYS); i++) {
        if (!(changed >> i & 1)) continue;
        // Another thread of the game may have asked at the same time.
        if (InterlockedCompareExchange(&told[user], before ^ (1L << i), before) != before) return ERROR_EMPTY;
        out->VirtualKey = KEYS[i];
        out->Unicode = 0;
        out->Flags = now >> i & 1 ? XINPUT_KEYSTROKE_KEYDOWN : XINPUT_KEYSTROKE_KEYUP;
        out->UserIndex = (BYTE)user;
        out->HidCode = 0;
        return ERROR_SUCCESS;
    }
    return ERROR_EMPTY;
}

DWORD WINAPI PadGetKeystroke(DWORD user, DWORD reserved, XINPUT_KEYSTROKE *out) {
    (void)reserved;
    if (!out || (user >= XUSER_MAX_COUNT && user != XUSER_INDEX_ANY)) return ERROR_BAD_ARGUMENTS;
    if (user != XUSER_INDEX_ANY) return keystroke(user, out);
    DWORD result = ERROR_DEVICE_NOT_CONNECTED;
    for (DWORD i = 0; i < PADS && result != ERROR_SUCCESS; i++) {
        const DWORD answer = keystroke(i, out);
        if (answer != ERROR_DEVICE_NOT_CONNECTED) result = answer;
    }
    return result;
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
