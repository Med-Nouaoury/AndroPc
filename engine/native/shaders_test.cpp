/* Tests in which order DXVK prepares a game's shaders, see DxvkPipelineWorkers::rest.
 *
 * Makes many shaders, as a large game does while it loads, and draws with every tenth. "play" shows pictures
 * with much in them, brings most shaders only then, and prints how many were prepared in a second. "again" is the start
 * after the graphics driver has changed: only a loading screen, until a third is ready. Run by "python -I engine/native.py test". */
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

static constexpr int SHADERS = 1200, USED_EVERY = 10;

static void check(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    printf("%s failed: %08lx\n", what, static_cast<unsigned long>(result));
    exit(2);
}

// Every shader is a different one, and is some work for the driver.
static const char SOURCE[] = R"(
cbuffer c : register(b0) { float4 v[8]; };
float4 corners(uint n : SV_VertexID) : SV_Position { return float4(n & 1 ? 1 : -1, n & 2 ? 1 : -1, 0.5, 1); }
float4 pixel(float4 at : SV_Position) : SV_Target {
    float4 sum = at * WHICH;
    [unroll] for (int i = 0; i < 60; i++) sum = sin(sum.yzwx * (i + WHICH)) + sqrt(abs(sum.zwxy)) * v[(i + WHICH) % 8];
    return sum;
})";

static ID3DBlob* compile(const char* entry, const char* profile, int which) {
    const std::string number = std::to_string(which);
    const D3D_SHADER_MACRO macros[] = {{"WHICH", number.c_str()}, {nullptr, nullptr}};
    ID3DBlob* code = nullptr;
    check(D3DCompile(SOURCE, sizeof(SOURCE) - 1, nullptr, macros, nullptr, entry, profile, D3DCOMPILE_SKIP_OPTIMIZATION, 0, &code, nullptr), entry);
    return code;
}

// The layer has the file open for itself, but its size can be asked for.
static int prepared() {
    static std::wstring list;
    WIN32_FIND_DATAW found;
    if (list.empty()) {
        HANDLE search = FindFirstFileW(L"*.ready", &found);
        if (search == INVALID_HANDLE_VALUE) return 0;
        FindClose(search);
        list = found.cFileName;
    }
    HANDLE file = CreateFileW(list.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER size{};
    if (file == INVALID_HANDLE_VALUE) return 0;
    GetFileSizeEx(file, &size);
    CloseHandle(file);
    return static_cast<int>((size.QuadPart - 36) / 56);
}

int wmain(int count, wchar_t** words) {
    if (count < 2) return 2;
    const bool again = !wcscmp(words[1], L"again");
    std::vector<ID3DBlob*> codes(SHADERS);
    // Microsoft's compiler takes most of the time, and every start needs the same.
    static constexpr char KEPT[] = "shaders.bin";
    if (FILE* kept = fopen(KEPT, "rb")) {
        for (ID3DBlob*& code : codes) {
            uint32_t size = 0;
            if (fread(&size, sizeof(size), 1, kept) != 1) return 2;
            check(D3DCreateBlob(size, &code), "memory");
            if (fread(code->GetBufferPointer(), size, 1, kept) != 1) return 2;
        }
        fclose(kept);
    } else {
        std::vector<std::thread> threads;
        const int many = std::max(4u, std::thread::hardware_concurrency()) - 2;
        for (int t = 0; t < many; t++) threads.emplace_back([&, t] { for (int i = t; i < SHADERS; i += many) codes[i] = compile("pixel", "ps_5_0", i + 1); });
        for (auto& thread : threads) thread.join();
        kept = fopen(KEPT, "wb");
        for (ID3DBlob* code : codes) {
            const uint32_t size = static_cast<uint32_t>(code->GetBufferSize());
            if (!kept || fwrite(&size, sizeof(size), 1, kept) != 1 || fwrite(code->GetBufferPointer(), size, 1, kept) != 1) return 2;
        }
        fclose(kept);
    }

    HWND window = CreateWindowExW(0, L"STATIC", L"shaders", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    DXGI_SWAP_CHAIN_DESC about{};
    about.BufferDesc = {64, 64, {0, 0}, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED, DXGI_MODE_SCALING_UNSPECIFIED};
    about.SampleDesc.Count = 1;
    about.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    about.BufferCount = 2;
    about.OutputWindow = window;
    about.Windowed = TRUE;
    IDXGISwapChain* chain;
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    check(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &about, &chain, &device, nullptr, &context), "device");
    ID3D11Texture2D* back;
    ID3D11RenderTargetView* target;
    check(chain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back)), "picture");
    check(device->CreateRenderTargetView(back, nullptr, &target), "target");

    ID3DBlob* code = compile("corners", "vs_5_0", 0);
    ID3D11VertexShader* corners;
    check(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &corners), "vertex shader");
    std::vector<ID3D11PixelShader*> shaders(SHADERS);
    // The ones that are drawn with, the others, or all of them in their order.
    const auto make = [&](bool drawn, bool others) {
        for (int i = 0; i < SHADERS; i++) {
            if (i % USED_EVERY ? others : drawn) check(device->CreatePixelShader(codes[i]->GetBufferPointer(), codes[i]->GetBufferSize(), nullptr, &shaders[i]), "pixel shader");
        }
    };

    const D3D11_VIEWPORT all{0, 0, 64, 64, 0, 1};
    const auto show = [&](int draws) {
        context->OMSetRenderTargets(1, &target, nullptr);
        context->RSSetViewports(1, &all);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetShader(corners, nullptr, 0);
        for (int i = 0; i < draws; i++) {
            // On a loading screen always the same
            context->PSSetShader(shaders[draws > 1 ? i * USED_EVERY % SHADERS : 0], nullptr, 0);
            context->Draw(4, 0);
        }
        check(chain->Present(0, 0), "show");
        Sleep(15);
    };
    if (again) {
        const DWORD start = GetTickCount();
        make(true, true);
        while (prepared() < SHADERS / 3 && GetTickCount() - start < 20000) show(1);
        printf("%.1f a second on a loading screen, then stopped at %d\n", prepared() * 1000.0 / (GetTickCount() - start + 1), prepared());
    } else {
        // At first the pictures wait for the shaders that they are drawn with. The layer holds no more than a few pictures back.
        // The others come once the layer knows that somebody plays, as when a game goes on to the next place. A fast PC has
        // all of them ready before that otherwise.
        make(true, false);
        for (int i = 0; i < 12; i++) show(500);
        // First the layer also makes faster versions of those that are drawn with.
        for (DWORD start = GetTickCount(); GetTickCount() - start < 5000;) show(500);
        make(false, true);
        const int before = prepared();
        const DWORD start = GetTickCount();
        while (GetTickCount() - start < 2000 && prepared() < SHADERS) show(500);
        printf("%.1f a second while playing\n", (prepared() - before) * 1000.0 / (GetTickCount() - start + 1));
    }
    fflush(stdout);
    // As Android does it
    TerminateProcess(GetCurrentProcess(), 0);
}
