// A Windows program that checks what kinds of games need besides DirectX 9, 11 and 12, which engine/gfxtest*
// covers. Built for 32 and 64 bits. Without arguments it opens itself once for every need, so that a crash
// in one does not end the others, and prints "need NAME BITS=ok" or "=failed" for each.
#define WIN32_LEAN_AND_MEAN
#define INITGUID
#define SECURITY_WIN32
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <objbase.h>
#include <d3d9.h>
#include <d3d10.h>
#include <d3dcompiler.h>
#include <dinput.h>
#include <dshow.h>
#include <dsound.h>
#include <dwrite.h>
#include <GL/gl.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <security.h>
#include <schannel.h>
#include <winhttp.h>
#include <xaudio2.h>
#include <xinput.h>
#include <math.h>
#include <stdio.h>
#include <string>

#include "needs.h"

static const int BITS = sizeof(void *) * 8;

// The libraries that games bring along or expect, and one function of each.
static void runtimes() {
    static const struct { const wchar_t *library; const char *function; } wanted[] = {
        {L"msvcr71", "malloc"}, {L"msvcr80", "malloc"}, {L"msvcr90", "malloc"}, {L"msvcr100", "malloc"}, {L"msvcr110", "malloc"},
        {L"msvcr120", "malloc"}, {L"msvcp100", nullptr}, {L"msvcp120", nullptr}, {L"msvcp140", nullptr}, {L"vcruntime140", "memcpy"},
        {L"ucrtbase", "malloc"}, {L"concrt140", nullptr}, {L"vcomp140", "omp_get_num_threads"}, {L"mfc42", nullptr},
        {L"d3dx9_24", "D3DXMatrixMultiply"}, {L"d3dx9_31", "D3DXMatrixMultiply"}, {L"d3dx9_43", "D3DXMatrixMultiply"},
        {L"d3dx10_43", nullptr}, {L"d3dx11_43", nullptr}, {L"d3dcompiler_43", "D3DCompile"}, {L"d3dcompiler_47", "D3DCompile"},
        {L"x3daudio1_7", nullptr}, {L"xapofx1_5", nullptr},
    };
    std::string missing;
    for (auto &w : wanted) {
        HMODULE module = LoadLibraryW(w.library);
        if (!module || (w.function && !GetProcAddress(module, w.function))) {
            char name[32];
            WideCharToMultiByte(CP_ACP, 0, w.library, -1, name, sizeof name, nullptr, nullptr);
            missing += std::string(" ") + name;
        }
    }
    // Old ones come with a game that needs them, so a missing one is only written down.
    printf("  missing libraries:%s\n", missing.empty() ? " none" : missing.c_str());

    static const char shader[] = "cbuffer b { float4x4 m; }; float4 main(float4 p : POSITION) : SV_Position { return mul(m, normalize(p)); }";
    static const char old[] = "float4x4 m; float4 main(float4 p : POSITION) : POSITION { return mul(p, m); }";
    auto compile = function<pD3DCompile>(L"d3dcompiler_47", "D3DCompile");
    ID3DBlob *code = nullptr;
    HRESULT result = compile ? compile(shader, sizeof shader - 1, nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &code, nullptr) : E_FAIL;
    check("compiles a shader for DirectX 11", result);
    code = nullptr;
    result = compile ? compile(old, sizeof old - 1, nullptr, nullptr, nullptr, "main", "vs_3_0", 0, 0, &code, nullptr) : E_FAIL;
    check("compiles a shader for DirectX 9", result);
}

// Plays a quiet tone and checks that Windows really moves through it.
static void sound() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    static short tone[44100];
    for (int i = 0; i < 44100; i++) tone[i] = short(200 * sin(i * 0.06));
    WAVEFORMATEX format = {WAVE_FORMAT_PCM, 1, 44100, 88200, 2, 16, 0};

    auto create = function<HRESULT(WINAPI *)(const GUID *, IDirectSound8 **, IUnknown *)>(L"dsound", "DirectSoundCreate8");
    IDirectSound8 *direct = nullptr;
    HRESULT result = create ? create(nullptr, &direct, nullptr) : E_FAIL;
    if (check("DirectSound", result)) {
        direct->SetCooperativeLevel(make_window(), DSSCL_PRIORITY);
        DSBUFFERDESC about = {sizeof about, DSBCAPS_GLOBALFOCUS | DSBCAPS_GETCURRENTPOSITION2, sizeof tone, 0, &format, {}};
        IDirectSoundBuffer *buffer = nullptr;
        void *data = nullptr;
        DWORD size = 0, at = 0;
        result = direct->CreateSoundBuffer(&about, &buffer, nullptr);
        if (SUCCEEDED(result)) result = buffer->Lock(0, 0, &data, &size, nullptr, nullptr, DSBLOCK_ENTIREBUFFER);
        if (SUCCEEDED(result)) {
            memcpy(data, tone, size);
            buffer->Unlock(data, size, nullptr, 0);
            result = buffer->Play(0, 0, 0);
            Sleep(400);
            buffer->GetCurrentPosition(&at, nullptr);
        }
        check("DirectSound plays", at > 8000 && at < 80000, SUCCEEDED(result) ? long(at) : result);
    }
    using Create2 = HRESULT(WINAPI *)(IXAudio2 **, UINT32, XAUDIO2_PROCESSOR);
    for (const wchar_t *library : {L"xaudio2_8", L"xaudio2_9"}) {
        auto create2 = function<Create2>(library, "XAudio2Create");
        IXAudio2 *audio = nullptr;
        IXAudio2MasteringVoice *master = nullptr;
        IXAudio2SourceVoice *voice = nullptr;
        result = create2 ? create2(&audio, 0, 1) : E_FAIL;
        if (SUCCEEDED(result)) result = audio->CreateMasteringVoice(&master);
        if (SUCCEEDED(result)) result = audio->CreateSourceVoice(&voice, &format);
        XAUDIO2_VOICE_STATE state = {};
        if (SUCCEEDED(result)) {
            XAUDIO2_BUFFER buffer = {XAUDIO2_END_OF_STREAM, sizeof tone, reinterpret_cast<BYTE *>(tone)};
            voice->SubmitSourceBuffer(&buffer);
            voice->Start();
            Sleep(400);
            voice->GetState(&state);
        }
        check(library[8] == L'8' ? "XAudio 2.8 plays" : "XAudio 2.9 plays", state.SamplesPlayed > 4000, SUCCEEDED(result) ? long(state.SamplesPlayed) : result);
    }
    // XAudio 2.7, which most games from 2008 to 2015 use, is found through the registry.
    static const GUID XAUDIO27 = {0x5a508685, 0xa254, 0x4fba, {0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf}};
    IUnknown *seven = nullptr;
    result = CoCreateInstance(XAUDIO27, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUnknown), reinterpret_cast<void **>(&seven));
    printf("  XAudio 2.7=%s\n", SUCCEEDED(result) ? "ok" : "not installed");
}

static std::wstring sample(int id, const wchar_t *name) {
    wchar_t folder[MAX_PATH];
    GetTempPathW(MAX_PATH, folder);
    std::wstring path = std::wstring(folder) + name;
    HRSRC about = FindResourceW(nullptr, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD written = 0;
    WriteFile(file, LockResource(LoadResource(nullptr, about)), SizeofResource(nullptr, about), &written, nullptr);
    CloseHandle(file);
    return path;
}

// The samples show red and then blue for one second each, at 25 pictures per second, with a tone.
static void media_foundation(const char *name, const std::wstring &path) {
    IMFAttributes *attributes = nullptr;
    IMFSourceReader *reader = nullptr;
    MFCreateAttributes(&attributes, 1);
    attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    HRESULT result = MFCreateSourceReaderFromURL(path.c_str(), attributes, &reader);
    int pictures = 0, red = 0, blue = 0, loud = 0;
    DWORD last = 0;
    for (int audio = 0; audio < 2 && SUCCEEDED(result); audio++) {
        const DWORD stream = audio ? MF_SOURCE_READER_FIRST_AUDIO_STREAM : MF_SOURCE_READER_FIRST_VIDEO_STREAM;
        IMFMediaType *type = nullptr;
        MFCreateMediaType(&type);
        type->SetGUID(MF_MT_MAJOR_TYPE, audio ? MFMediaType_Audio : MFMediaType_Video);
        type->SetGUID(MF_MT_SUBTYPE, audio ? MFAudioFormat_PCM : MFVideoFormat_RGB32);
        result = reader->SetCurrentMediaType(stream, nullptr, type);
        if (FAILED(result)) break;
        reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        reader->SetStreamSelection(stream, TRUE);
        if (audio) {
            PROPVARIANT start;
            PropVariantInit(&start);
            start.vt = VT_I8;
            reader->SetCurrentPosition(GUID{}, start);
        }
        for (int i = 0; i < 500; i++) {
            DWORD flags = 0;
            IMFSample *part = nullptr;
            IMFMediaBuffer *buffer = nullptr;
            BYTE *data = nullptr;
            DWORD size = 0;
            result = reader->ReadSample(stream, 0, nullptr, &flags, nullptr, &part);
            if (FAILED(result) || flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
            if (!part) continue;
            if (SUCCEEDED(part->ConvertToContiguousBuffer(&buffer)) && SUCCEEDED(buffer->Lock(&data, nullptr, &size))) {
                if (audio) {
                    for (DWORD k = 0; k + 1 < size; k += 2) loud += abs(*reinterpret_cast<short *>(data + k)) > 500;
                } else if (size > 4) {
                    const BYTE *pixel = data + (size / 2 & ~3u) + 160 * 2;
                    pictures++;
                    last = *reinterpret_cast<const DWORD *>(pixel);
                    red += pixel[2] > 200 && pixel[0] < 60;
                    blue += pixel[0] > 200 && pixel[2] < 60;
                }
                buffer->Unlock();
            }
            if (buffer) buffer->Release();
            part->Release();
        }
    }
    printf("  %s: %d pictures, %d red, %d blue, the last is %06lx, %d loud samples\n", name, pictures, red, blue, last & 0xffffff, loud);
    check(name, pictures >= 45 && red >= 20 && blue >= 20 && loud > 10000, result);
}

static void video() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (!check("Media Foundation", MFStartup(MF_VERSION))) return;
    const std::wstring mp4 = sample(1, L"playcrest.mp4"), wmv = sample(2, L"playcrest.wmv");
    media_foundation("MP4 with H.264", mp4);
    media_foundation("WMV", wmv);

    IGraphBuilder *graph = nullptr;
    IMediaControl *control = nullptr;
    IMediaEvent *events = nullptr;
    IVideoWindow *window = nullptr;
    HRESULT result = CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_IGraphBuilder, reinterpret_cast<void **>(&graph));
    if (SUCCEEDED(result)) result = graph->RenderFile(wmv.c_str(), nullptr);
    long code = 0;
    if (result == S_OK) {
        graph->QueryInterface(IID_IMediaControl, reinterpret_cast<void **>(&control));
        graph->QueryInterface(IID_IMediaEvent, reinterpret_cast<void **>(&events));
        if (SUCCEEDED(graph->QueryInterface(IID_IVideoWindow, reinterpret_cast<void **>(&window)))) window->put_AutoShow(OAFALSE);
        control->Run();
        events->WaitForCompletion(8000, &code);
        control->Stop();
    }
    check("WMV through DirectShow", result == S_OK && code == EC_COMPLETE, result ? result : code);
    DeleteFileW(mp4.c_str());
    DeleteFileW(wmv.c_str());
}

static void opengl() {
    HDC dc = GetDC(make_window());
    PIXELFORMATDESCRIPTOR about = {sizeof about, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32};
    about.cDepthBits = 24;
    const int format = ChoosePixelFormat(dc, &about);
    DescribePixelFormat(dc, format, sizeof about, &about);
    if (!check("pixel format", format && SetPixelFormat(dc, format, &about), GetLastError())) return;
    HGLRC first = wglCreateContext(dc);
    if (!check("context", first && wglMakeCurrent(dc, first), GetLastError())) return;
    auto text = [](GLenum what) { auto s = reinterpret_cast<const char *>(glGetString(what)); return s ? s : "none"; };
    printf("  OpenGL %s, %s\n", text(GL_VERSION), text(GL_RENDERER));
    // Windows itself answers with a slow OpenGL 1.1 when there is no driver.
    check("drawn by the graphics chip", !strstr(text(GL_RENDERER), "GDI Generic"));

    glViewport(0, 0, 320, 240);
    glClearColor(0, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glColor3f(1, 0, 0);
    glBegin(GL_TRIANGLES);
    glVertex2f(-1, -1);
    glVertex2f(1, -1);
    glVertex2f(-1, 1);
    glEnd();
    BYTE low[4] = {}, high[4] = {};
    glReadPixels(40, 40, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, low);
    glReadPixels(300, 220, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, high);
    check("draws like games before 2005", low[0] > 250 && low[2] < 5 && high[2] > 250 && high[0] < 5);

    using Attributes = HGLRC(WINAPI *)(HDC, HGLRC, const int *);
    auto create = reinterpret_cast<Attributes>(reinterpret_cast<void *>(wglGetProcAddress("wglCreateContextAttribsARB")));
    const int wanted[] = {0x2091, 3, 0x2092, 3, 0x9126, 1, 0};  // version 3.3, core
    HGLRC modern = create ? create(dc, nullptr, wanted) : nullptr;
    if (!check("OpenGL 3.3", modern && wglMakeCurrent(dc, modern), GetLastError())) return;
#define GL(result, name, ...) auto name = reinterpret_cast<result(APIENTRY *)(__VA_ARGS__)>(reinterpret_cast<void *>(wglGetProcAddress("gl" #name)))
    GL(GLuint, CreateShader, GLenum);
    GL(void, ShaderSource, GLuint, GLsizei, const char *const *, const GLint *);
    GL(void, CompileShader, GLuint);
    GL(GLuint, CreateProgram, void);
    GL(void, AttachShader, GLuint, GLuint);
    GL(void, LinkProgram, GLuint);
    GL(void, UseProgram, GLuint);
    GL(void, GetProgramiv, GLuint, GLenum, GLint *);
    GL(void, GenVertexArrays, GLsizei, GLuint *);
    GL(void, BindVertexArray, GLuint);
    const char *vertex = "#version 330 core\nvoid main() { vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1); gl_Position = vec4(p * 4.0 - 1.0, 0, 1); }";
    const char *pixel = "#version 330 core\nout vec4 color; void main() { color = vec4(0, gl_FragCoord.x < 160.0 ? 1.0 : 0.0, 1, 1); }";
    GLuint program = CreateProgram(), array = 0;
    for (auto [kind, source] : {std::pair{0x8B31, vertex}, std::pair{0x8B30, pixel}}) {
        GLuint shader = CreateShader(kind);
        ShaderSource(shader, 1, &source, nullptr);
        CompileShader(shader);
        AttachShader(program, shader);
    }
    LinkProgram(program);
    GLint linked = 0;
    GetProgramiv(program, 0x8B82, &linked);
    GenVertexArrays(1, &array);
    BindVertexArray(array);
    UseProgram(program);
    glViewport(0, 0, 320, 240);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glReadPixels(40, 40, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, low);
    glReadPixels(300, 220, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, high);
    check("draws with shaders", linked && low[1] > 250 && high[1] < 5 && high[2] > 250);
    check("shows the picture", SwapBuffers(dc) != 0, GetLastError());

    // Wine's own DirectX waits like this, with the longest time that fits.
    GL(void *, FenceSync, GLenum, GLbitfield);
    GL(GLenum, ClientWaitSync, void *, GLbitfield, unsigned long long);
    if (!check("can wait", FenceSync && ClientWaitSync)) return;
    int waited = 0;
    for (int i = 0; i < 20; i++) {
        for (int n = 0; n < 200; n++) glDrawArrays(GL_TRIANGLES, 0, 3);
        const GLenum answer = ClientWaitSync(FenceSync(0x9117, 0), 1, ~0ull >> 1);
        waited += answer == 0x911A || answer == 0x911C;  // already done, or done now
    }
    check("waits for the graphics chip", waited == 20, waited);
}

// The Windows SDK no longer has d3d8.h, so the few functions needed are called by their place in the table.
static void directx8() {
    auto create = function<void ***(WINAPI *)(UINT)>(L"d3d8", "Direct3DCreate8");
    void ***d3d = create ? create(220) : nullptr;
    if (!check("DirectX 8", d3d != nullptr)) return;
    struct { UINT width, height, format, count, samples, swap; HWND window; BOOL windowed, depth; UINT depth_format; DWORD flags; UINT hertz, interval; }
        about = {320, 240, 22, 1, 0, 1, make_window(), TRUE, FALSE, 0, 0, 0, 0};
    void ***device = nullptr;
    auto make = reinterpret_cast<HRESULT(WINAPI *)(void *, UINT, UINT, HWND, DWORD, void *, void ****)>((*d3d)[15]);
    HRESULT result = make(d3d, 0, 1, about.window, 0x40, &about, &device);
    if (!check("device", result)) return;
    auto clear = reinterpret_cast<HRESULT(WINAPI *)(void *, DWORD, const void *, DWORD, DWORD, float, DWORD)>((*device)[36]);
    auto present = reinterpret_cast<HRESULT(WINAPI *)(void *, const RECT *, const RECT *, HWND, const void *)>((*device)[15]);
    result = clear(device, 0, nullptr, 1, 0xff204080, 1, 0);
    for (int i = 0; i < 5 && SUCCEEDED(result); i++) result = present(device, nullptr, nullptr, nullptr, nullptr);
    check("shows pictures", result);
}

static void directx10() {
    auto create = function<decltype(&D3D10CreateDevice)>(L"d3d10", "D3D10CreateDevice");
    ID3D10Device *device = nullptr;
    HRESULT result = create ? create(nullptr, D3D10_DRIVER_TYPE_HARDWARE, nullptr, 0, D3D10_SDK_VERSION, &device) : E_FAIL;
    if (!check("DirectX 10", result)) return;
    D3D10_TEXTURE2D_DESC about = {16, 16, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D10_USAGE_DEFAULT, D3D10_BIND_RENDER_TARGET, 0, 0};
    ID3D10Texture2D *target = nullptr, *copy = nullptr;
    ID3D10RenderTargetView *view = nullptr;
    result = device->CreateTexture2D(&about, nullptr, &target);
    about.Usage = D3D10_USAGE_STAGING;
    about.BindFlags = 0;
    about.CPUAccessFlags = D3D10_CPU_ACCESS_READ;
    if (SUCCEEDED(result)) result = device->CreateTexture2D(&about, nullptr, &copy);
    if (SUCCEEDED(result)) result = device->CreateRenderTargetView(target, nullptr, &view);
    D3D10_MAPPED_TEXTURE2D area = {};
    if (SUCCEEDED(result)) {
        const float color[] = {1, 0, 1, 1};
        device->ClearRenderTargetView(view, color);
        device->CopyResource(copy, target);
        result = copy->Map(0, D3D10_MAP_READ, 0, &area);
    }
    check("draws", SUCCEEDED(result) && *static_cast<unsigned *>(area.pData) == 0xffff00ff, result);
}

static void vulkan() {
    struct Info { int type; const void *next; UINT flags; const void *app; UINT layers; const char *const *layer; UINT count; const char *const *names; };
    using Function = void(WINAPI *)();
    auto find = function<Function(WINAPI *)(void *, const char *)>(L"vulkan-1", "vkGetInstanceProcAddr");
    if (!check("library", find != nullptr)) return;
    const char *names[] = {"VK_KHR_surface", "VK_KHR_win32_surface"};
    Info about = {1, nullptr, 0, nullptr, 0, nullptr, 2, names};
    void *instance = nullptr, *device = nullptr;
    int result = reinterpret_cast<int(WINAPI *)(const Info *, void *, void **)>(find(nullptr, "vkCreateInstance"))(&about, nullptr, &instance);
    if (!check("instance", result == 0, result)) return;
    UINT count = 1;
    result = reinterpret_cast<int(WINAPI *)(void *, UINT *, void **)>(find(instance, "vkEnumeratePhysicalDevices"))(instance, &count, &device);
    static UINT properties[1024];
    if (count) reinterpret_cast<void(WINAPI *)(void *, UINT *)>(find(instance, "vkGetPhysicalDeviceProperties"))(device, properties);
    printf("  Vulkan %u.%u, %s\n", properties[0] >> 22, properties[0] >> 12 & 1023, reinterpret_cast<char *>(properties + 5));
    check("graphics chip", count == 1 && properties[0] >= (1u << 22 | 1 << 12), result);
}

// Parts first, which needs no network, then a page.
static void secure() {
    CredHandle handle;
    TimeStamp until;
    SCHANNEL_CRED about = {SCHANNEL_CRED_VERSION};
    wchar_t name[] = UNISP_NAME_W;
    SECURITY_STATUS status = AcquireCredentialsHandleW(nullptr, name, SECPKG_CRED_OUTBOUND, nullptr, &about, nullptr, nullptr, &handle, &until);
    if (!check("encryption", status == SEC_E_OK, status)) return;
    HINTERNET session = WinHttpOpen(L"Playcrest", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0);
    WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000);
    HINTERNET site = WinHttpConnect(session, L"example.com", 443, 0);
    HINTERNET page = WinHttpOpenRequest(site, L"GET", L"/", nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE);
    DWORD code = 0, size = sizeof code;
    bool ok = WinHttpSendRequest(page, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(page, nullptr);
    const DWORD error = GetLastError();
    if (ok) WinHttpQueryHeaders(page, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &size, nullptr);
    check("opens a secure page", code == 200, ok ? code : error);
}

static BOOL CALLBACK count_device(const DIDEVICEINSTANCEW *, void *count) { ++*static_cast<int *>(count); return DIENUM_CONTINUE; }

static void controllers() {
    auto state = function<DWORD(WINAPI *)(DWORD, XINPUT_STATE *)>(L"xinput1_3", "XInputGetState");
    XINPUT_STATE pad = {};
    const DWORD answer = state ? state(0, &pad) : ERROR_NOT_FOUND;
    // Without a controller, as on a computer, the library still has to answer.
    check("Xbox controller library", answer == ERROR_SUCCESS || answer == ERROR_DEVICE_NOT_CONNECTED, answer);
    printf("  Xbox controller=%s\n", answer == ERROR_SUCCESS ? "connected" : "none");
    IDirectInput8W *input = nullptr;
    auto create = function<decltype(&DirectInput8Create)>(L"dinput8", "DirectInput8Create");
    HRESULT result = create ? create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void **>(&input), nullptr) : E_FAIL;
    if (!check("DirectInput", result)) return;
    int found = 0, pads = 0;
    input->EnumDevices(DI8DEVCLASS_ALL, count_device, &found, DIEDFL_ATTACHEDONLY);
    input->EnumDevices(DI8DEVCLASS_GAMECTRL, count_device, &pads, DIEDFL_ATTACHEDONLY);
    check("mouse and keyboard", found - pads >= 2, found);
    printf("  DirectInput controllers=%d\n", pads);
    if (answer != ERROR_SUCCESS) return;
    // The same controller has to reach the games that do not ask XInput. Windows needs a moment to find it.
    for (int i = 0; !pads && i < 50; i++) {
        Sleep(100);
        input->EnumDevices(DI8DEVCLASS_GAMECTRL, count_device, &pads, DIEDFL_ATTACHEDONLY);
    }
    check("controller in DirectInput", pads > 0, pads);
    JOYINFOEX place = {sizeof place, JOY_RETURNALL};
    const MMRESULT old = joyGetPosEx(JOYSTICKID1, &place);
    check("controller for the oldest games", old == JOYERR_NOERROR, old);
    RAWINPUTDEVICELIST list[64];
    UINT room = 64;
    const UINT devices = GetRawInputDeviceList(list, &room, sizeof *list);
    int raw = 0;
    for (UINT i = 0; devices != UINT(-1) && i < devices; i++) {
        RID_DEVICE_INFO about = {sizeof about};
        UINT size = sizeof about;
        if (list[i].dwType != RIM_TYPEHID || GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &about, &size) == UINT(-1)) continue;
        raw += about.hid.usUsagePage == 1 && (about.hid.usUsage == 4 || about.hid.usUsage == 5);
    }
    check("controller in raw input", raw > 0, raw);
}

static void text() {
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO about = {{sizeof(BITMAPINFOHEADER), 200, -40, 1, 32}};
    DWORD *pixels = nullptr;
    SelectObject(dc, CreateDIBSection(dc, &about, DIB_RGB_COLORS, reinterpret_cast<void **>(&pixels), nullptr, 0));
    auto ink = [&](const wchar_t *font, const wchar_t *words) {
        memset(pixels, 0, 200 * 40 * 4);
        SelectObject(dc, CreateFontW(-28, 0, 0, 0, 400, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, font));
        SetTextColor(dc, 0xffffff);
        SetBkMode(dc, TRANSPARENT);
        TextOutW(dc, 2, 2, words, lstrlenW(words));
        GdiFlush();
        int lit = 0;
        for (int i = 0; i < 200 * 40; i++) lit += (pixels[i] & 0xff) > 128;
        return lit;
    };
    const int latin = ink(L"Arial", L"Playcrest"), wide = ink(L"Arial", L"WWWW"), thin = ink(L"Arial", L"iiii");
    printf("  lit pixels: %d, %d, %d\n", latin, wide, thin);
    check("draws letters", latin > 200 && wide > thin * 2);
    auto create = function<HRESULT(WINAPI *)(DWRITE_FACTORY_TYPE, REFIID, IUnknown **)>(L"dwrite", "DWriteCreateFactory");
    IDWriteFactory *factory = nullptr;
    IDWriteFontCollection *fonts = nullptr;
    HRESULT result = create ? create(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(&factory)) : E_FAIL;
    if (SUCCEEDED(result)) result = factory->GetSystemFontCollection(&fonts);
    check("DirectWrite fonts", SUCCEEDED(result) && fonts->GetFontFamilyCount() > 0, result);
}

static const struct { const char *name; void (*run)(); } NEEDS[] = {
    {"runtimes", runtimes}, {"sound", sound}, {"video", video}, {"opengl", opengl}, {"directdraw", directdraw}, {"directx8", directx8},
    {"directx10", directx10}, {"vulkan", vulkan}, {"secure", secure}, {"controllers", controllers}, {"text", text},
};

static void open(const char *name, std::string line) {
    STARTUPINFOA start = {sizeof start};
    PROCESS_INFORMATION made = {};
    DWORD code = 1;
    const ULONGLONG begin = GetTickCount64();
    printf("%s, %d bits\n", name, BITS);
    fflush(stdout);
    if (CreateProcessA(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &made)) {
        if (WaitForSingleObject(made.hProcess, 25000) != WAIT_OBJECT_0) {
            printf("  no answer for 25 seconds\n");
            TerminateProcess(made.hProcess, 1);
            WaitForSingleObject(made.hProcess, 2000);
        }
        GetExitCodeProcess(made.hProcess, &code);
    } else {
        printf("  does not start, error %lu\n", GetLastError());
    }
    if (code > 1) printf("  ended with %08lx\n", code);
    printf("need %s %d=%s (%llu ms)\n", name, BITS, code ? "failed" : "ok", GetTickCount64() - begin);
    fflush(stdout);
}

int main(int count, char **arguments) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (count > 1) {
        for (auto &need : NEEDS) {
            if (!strcmp(need.name, arguments[1])) {
                need.run();
                // Libraries of graphics drivers may hang while they are unloaded, which says nothing about games.
                fflush(stdout);
                TerminateProcess(GetCurrentProcess(), failures != 0);
            }
        }
        return 2;
    }
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, sizeof path);
    for (auto &need : NEEDS) {
        // Windows has no DirectX 8 for 64-bit programs.
        if (BITS == 32 || strcmp(need.name, "directx8")) open(need.name, std::string("\"") + path + "\" " + need.name);
    }
    // A .NET program, which lies beside this one.
    const std::string folder = std::string(path).substr(0, std::string(path).rfind('\\') + 1);
    open("dotnet", "\"" + folder + (BITS == 64 ? "needsnet64.exe\"" : "needsnet.exe\""));
    printf("result=ok\n");
    return 0;
}
