// A 32-bit Windows program that draws with DirectX 9 the way GTA IV does: shaders, a compressed
// texture and a depth buffer. It reads its picture back to check it.
// Prints key=value lines; the last one is result=ok or result=failed.
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <math.h>
#include <mmsystem.h>
#include <stdio.h>

#include "vertex.h"
#include "pixel.h"

enum { WIDTH = 1024, HEIGHT = 768, SECONDS = 10 };

struct corner { float x, y, z; D3DCOLOR color; float u, v; };

static int failures;
static volatile LONG clicks, moves, keys;

static void check(const char *name, HRESULT result) {
    if (SUCCEEDED(result)) printf("%s=ok\n", name);
    else printf("%s=failed %08lx\n", name, result);
    fflush(stdout);
    if (FAILED(result)) failures++;
}

static LRESULT CALLBACK on_message(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_LBUTTONDOWN) clicks++;
    if (message == WM_MOUSEMOVE) moves++;
    if (message == WM_KEYDOWN) keys++;
    return DefWindowProcW(window, message, w, l);
}

// A 4x4 texture of one color, compressed as DXT1.
static HRESULT make_texture(IDirect3DDevice9 *device, WORD color, IDirect3DTexture9 **texture) {
    D3DLOCKED_RECT area = {0};
    HRESULT result = IDirect3DDevice9_CreateTexture(device, 4, 4, 1, 0, D3DFMT_DXT1, D3DPOOL_MANAGED, texture, NULL);
    if (FAILED(result)) return result;
    result = IDirect3DTexture9_LockRect(*texture, 0, &area, NULL, 0);
    if (FAILED(result)) return result;
    ((WORD *)area.pBits)[0] = color;
    ((WORD *)area.pBits)[1] = 0;
    ((DWORD *)area.pBits)[1] = 0;
    return IDirect3DTexture9_UnlockRect(*texture, 0);
}

static int near_color(D3DCOLOR color, int r, int g, int b) {
    return abs((int)(color >> 16 & 255) - r) < 12 && abs((int)(color >> 8 & 255) - g) < 12 && abs((int)(color & 255) - b) < 12;
}

static HRESULT read_back(IDirect3DDevice9 *device, D3DCOLOR *middle, D3DCOLOR *corner) {
    IDirect3DSurface9 *back = NULL, *copy = NULL;
    D3DLOCKED_RECT area = {0};
    HRESULT result = IDirect3DDevice9_GetBackBuffer(device, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
    if (SUCCEEDED(result)) result = IDirect3DDevice9_CreateOffscreenPlainSurface(device, WIDTH, HEIGHT, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, NULL);
    if (SUCCEEDED(result)) result = IDirect3DDevice9_GetRenderTargetData(device, back, copy);
    if (SUCCEEDED(result)) result = IDirect3DSurface9_LockRect(copy, &area, NULL, D3DLOCK_READONLY);
    if (SUCCEEDED(result)) {
        *middle = *(D3DCOLOR *)((BYTE *)area.pBits + HEIGHT / 2 * area.Pitch + WIDTH / 2 * 4);
        *corner = *(D3DCOLOR *)((BYTE *)area.pBits + 8 * area.Pitch + 8 * 4);
        IDirect3DSurface9_UnlockRect(copy);
    }
    if (copy) IDirect3DSurface9_Release(copy);
    if (back) IDirect3DSurface9_Release(back);
    return result;
}

// A soft tone of one second. A computer may have no speakers, so it is only reported.
enum { RATE = 44100 };
static HWAVEOUT speaker;
static WAVEHDR tone;

static void start_tone(void) {
    static short samples[RATE];
    WAVEFORMATEX format = {WAVE_FORMAT_PCM, 1, RATE, RATE * 2, 2, 16, 0};
    for (int i = 0; i < RATE; i++) samples[i] = (short)(6000 * sinf(i * 440 * 6.2831853f / RATE) * sinf(i * 3.1415927f / RATE));
    tone.lpData = (char *)samples;
    tone.dwBufferLength = sizeof(samples);
    MMRESULT result = waveOutOpen(&speaker, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL);
    if (!result) result = waveOutPrepareHeader(speaker, &tone, sizeof(tone));
    if (!result) result = waveOutWrite(speaker, &tone, sizeof(tone));
    printf("sound: %u devices, %s %u\n", waveOutGetNumDevs(), result ? "error" : "started", result);
    fflush(stdout);
}

static void end_tone(void) {
    MMTIME time = {.wType = TIME_SAMPLES};
    if (!speaker || waveOutGetPosition(speaker, &time, sizeof(time))) return;
    printf("sound: %s, %lu of %d samples\n", tone.dwFlags & WHDR_DONE ? "played" : "not finished", time.u.sample, RATE);
    fflush(stdout);
}

int main(void) {
    printf("screen=%dx%d\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    WNDCLASSW class = {.lpfnWndProc = on_message, .hInstance = GetModuleHandleW(NULL), .lpszClassName = L"gfxtest"};
    RegisterClassW(&class);
    HWND window = CreateWindowExW(0, class.lpszClassName, L"AndroPC", WS_POPUP | WS_VISIBLE, 0, 0, WIDTH, HEIGHT, NULL, NULL, class.hInstance, NULL);
    check("window", window ? S_OK : E_FAIL);
    SetForegroundWindow(window);

    IDirect3D9 *d3d = Direct3DCreate9(D3D_SDK_VERSION);
    check("directx9", d3d ? S_OK : E_FAIL);
    if (!d3d) return printf("result=failed\n"), 1;
    D3DADAPTER_IDENTIFIER9 adapter = {0};
    check("adapter", IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &adapter));
    printf("adapter name: %s, modes: %u\n", adapter.Description, IDirect3D9_GetAdapterModeCount(d3d, 0, D3DFMT_X8R8G8B8));
    fflush(stdout);

    D3DPRESENT_PARAMETERS screen = {
        .BackBufferWidth = WIDTH, .BackBufferHeight = HEIGHT, .BackBufferFormat = D3DFMT_X8R8G8B8, .BackBufferCount = 1,
        .SwapEffect = D3DSWAPEFFECT_DISCARD, .hDeviceWindow = window, .Windowed = TRUE,
        .EnableAutoDepthStencil = TRUE, .AutoDepthStencilFormat = D3DFMT_D24S8, .PresentationInterval = D3DPRESENT_INTERVAL_ONE,
    };
    IDirect3DDevice9 *device = NULL;
    HRESULT result = IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_MULTITHREADED, &screen, &device);
    check("device", result);
    if (FAILED(result)) return printf("result=failed\n"), 1;
    printf("video memory: %u MB\n", IDirect3DDevice9_GetAvailableTextureMem(device) >> 20);

    static const D3DVERTEXELEMENT9 layout[] = {
        {0, 0, D3DDECLTYPE_FLOAT3, 0, D3DDECLUSAGE_POSITION, 0}, {0, 12, D3DDECLTYPE_D3DCOLOR, 0, D3DDECLUSAGE_COLOR, 0},
        {0, 16, D3DDECLTYPE_FLOAT2, 0, D3DDECLUSAGE_TEXCOORD, 0}, D3DDECL_END(),
    };
    IDirect3DVertexDeclaration9 *declaration = NULL;
    IDirect3DVertexShader9 *vertex = NULL;
    IDirect3DPixelShader9 *pixel = NULL;
    IDirect3DTexture9 *white = NULL, *orange = NULL;
    check("layout", IDirect3DDevice9_CreateVertexDeclaration(device, layout, &declaration));
    check("vertex shader", IDirect3DDevice9_CreateVertexShader(device, (const DWORD *)g_vs30_vertex, &vertex));
    check("pixel shader", IDirect3DDevice9_CreatePixelShader(device, (const DWORD *)g_ps30_pixel, &pixel));
    check("texture", make_texture(device, 0xffff, &white));
    check("second texture", make_texture(device, 0xfd20, &orange));
    if (failures) return printf("result=failed\n"), 1;

    // A colorful triangle, and behind it a rectangle that it partly covers.
    static const struct corner triangle[] = {
        {0, 0.8f, 0.2f, 0xffff4040, 0, 0}, {0.7f, -0.4f, 0.2f, 0xff40ff40, 1, 0}, {-0.7f, -0.4f, 0.2f, 0xff4060ff, 0, 1},
    };
    static const struct corner rectangle[] = {
        {-0.25f, 0.25f, 0.1f, 0xffffffff, 0, 0}, {0.25f, 0.25f, 0.1f, 0xffffffff, 1, 0},
        {-0.25f, -0.25f, 0.1f, 0xffffffff, 0, 1}, {0.25f, -0.25f, 0.1f, 0xffffffff, 1, 1},
    };
    LARGE_INTEGER unit, start, now;
    QueryPerformanceFrequency(&unit);
    QueryPerformanceCounter(&start);
    int frames = 0, checked = 0;
    start_tone();
    double seconds = 0;
    HRESULT drawn = S_OK;
    while (seconds < SECONDS && SUCCEEDED(drawn)) {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        float angle = (float)seconds, turn[4] = {cosf(angle), sinf(angle), (float)HEIGHT / WIDTH, 0};
        IDirect3DDevice9_Clear(device, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(16, 32, 64), 1, 0);
        drawn = IDirect3DDevice9_BeginScene(device);
        IDirect3DDevice9_SetRenderState(device, D3DRS_CULLMODE, D3DCULL_NONE);
        IDirect3DDevice9_SetVertexDeclaration(device, declaration);
        IDirect3DDevice9_SetVertexShader(device, vertex);
        IDirect3DDevice9_SetPixelShader(device, pixel);
        IDirect3DDevice9_SetVertexShaderConstantF(device, 0, turn, 1);
        // The rectangle is nearer although it is drawn first, so the triangle must stay behind it.
        IDirect3DDevice9_SetTexture(device, 0, (IDirect3DBaseTexture9 *)orange);
        if (SUCCEEDED(drawn)) drawn = IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLESTRIP, 2, rectangle, sizeof(*rectangle));
        IDirect3DDevice9_SetTexture(device, 0, (IDirect3DBaseTexture9 *)white);
        if (SUCCEEDED(drawn)) drawn = IDirect3DDevice9_DrawPrimitiveUP(device, D3DPT_TRIANGLELIST, 1, triangle, sizeof(*triangle));
        IDirect3DDevice9_EndScene(device);
        if (++frames == 10) {
            D3DCOLOR middle = 0, corner = 0;
            check("read back", read_back(device, &middle, &corner));
            printf("middle=%06lx corner=%06lx\n", middle & 0xffffff, corner & 0xffffff);
            check("middle color", near_color(middle, 255, 165, 0) ? S_OK : E_FAIL);
            check("corner color", near_color(corner, 16, 32, 64) ? S_OK : E_FAIL);
            checked = 1;
        }
        if (SUCCEEDED(drawn)) drawn = IDirect3DDevice9_Present(device, NULL, NULL, NULL, NULL);
        QueryPerformanceCounter(&now);
        seconds = (double)(now.QuadPart - start.QuadPart) / unit.QuadPart;
    }
    check("drawing", drawn);
    check("pictures", checked ? S_OK : E_FAIL);
    printf("frames=%d fps=%.1f\n", frames, frames / seconds);
    end_tone();
    printf("clicks=%ld moves=%ld keys=%ld\n", clicks, moves, keys);
    printf("result=%s\n", failures ? "failed" : "ok");
    return failures ? 1 : 0;
}
