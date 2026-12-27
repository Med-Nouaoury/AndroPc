// Checks what games from before 2002 draw with.
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#define DIRECT3D_VERSION 0x0700
#include <windows.h>
#include <ddraw.h>
#include <d3d.h>

#include "needs.h"

void directdraw() {
    auto create = function<HRESULT(WINAPI *)(GUID *, void **, REFIID, IUnknown *)>(L"ddraw", "DirectDrawCreateEx");
    IDirectDraw7 *draw = nullptr;
    HRESULT result = create ? create(nullptr, reinterpret_cast<void **>(&draw), IID_IDirectDraw7, nullptr) : E_FAIL;
    if (!check("DirectDraw", result)) return;
    draw->SetCooperativeLevel(make_window(), DDSCL_NORMAL);
    DDSURFACEDESC2 about = {sizeof about};
    about.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT;
    about.dwWidth = about.dwHeight = 64;
    about.ddpfPixelFormat = {sizeof(DDPIXELFORMAT), DDPF_RGB, 0, {32}, {0xff0000}, {0xff00}, {0xff}, {0}};
    about.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_3DDEVICE | DDSCAPS_VIDEOMEMORY;
    IDirectDrawSurface7 *from = nullptr, *to = nullptr;
    result = draw->CreateSurface(&about, &from, nullptr);
    if (SUCCEEDED(result)) result = draw->CreateSurface(&about, &to, nullptr);
    if (!check("surfaces", result)) return;
    auto middle = [](IDirectDrawSurface7 *surface) {
        DDSURFACEDESC2 area = {sizeof area};
        if (FAILED(surface->Lock(nullptr, &area, DDLOCK_WAIT | DDLOCK_READONLY, nullptr))) return 0xdeadbeefu;
        unsigned value = reinterpret_cast<unsigned *>(static_cast<BYTE *>(area.lpSurface) + 32 * area.lPitch)[32] & 0xffffff;
        surface->Unlock(nullptr);
        return value;
    };
    DDBLTFX fill = {sizeof fill};
    fill.dwFillColor = 0x00ff8020;
    result = from->Blt(nullptr, nullptr, nullptr, DDBLT_COLORFILL | DDBLT_WAIT, &fill);
    if (SUCCEEDED(result)) result = to->Blt(nullptr, from, nullptr, DDBLT_WAIT, nullptr);
    check("copies pictures", SUCCEEDED(result) && middle(to) == 0xff8020, SUCCEEDED(result) ? long(middle(to)) : result);

    // Windows has no DirectX 7 for 64-bit programs.
    if (sizeof(void *) == 8) return;
    IDirect3D7 *d3d = nullptr;
    IDirect3DDevice7 *device = nullptr;
    result = draw->QueryInterface(IID_IDirect3D7, reinterpret_cast<void **>(&d3d));
    if (SUCCEEDED(result)) result = d3d->CreateDevice(IID_IDirect3DHALDevice, to, &device);
    if (SUCCEEDED(result)) {
        D3DVIEWPORT7 view = {0, 0, 64, 64, 0, 1};
        device->SetViewport(&view);
        device->Clear(0, nullptr, D3DCLEAR_TARGET, 0xff0000ff, 1, 0);
        struct corner { float x, y, z, w; DWORD color; } corners[] = {{0, 0, 0, 1, 0xff00ff00}, {200, 0, 0, 1, 0xff00ff00}, {0, 200, 0, 1, 0xff00ff00}};
        device->SetRenderState(D3DRENDERSTATE_LIGHTING, FALSE);
        device->BeginScene();
        device->DrawPrimitive(D3DPT_TRIANGLELIST, D3DFVF_XYZRHW | D3DFVF_DIFFUSE, corners, 3, 0);
        device->EndScene();
    }
    check("DirectX 7 draws", SUCCEEDED(result) && middle(to) == 0x00ff00, SUCCEEDED(result) ? long(middle(to)) : result);
}
