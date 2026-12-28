// Measures the engine without a game, the same way in 32 and in 64 bits: the translated processor, the way of drawing
// commands through DirectX 11, the graphics chip, and memory. Built twice by build.bat.
// Prints key=value lines; the last one is result=ok or result=failed. Larger numbers are better.
#define NOMINMAX
#include <windows.h>
#include <d3d11.h>
#include <d3d12.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wrl/client.h>
#include <algorithm>
#include <thread>
#include <utility>
#include <vector>

#include "vertex.h"
#include "simple.h"
#include "costly.h"

using Microsoft::WRL::ComPtr;

namespace {

// The usual picture of the app on a wide phone.
constexpr UINT WIDTH = 1950, HEIGHT = 900, PICTURE = 512;
constexpr double SECONDS = 1.5;

int failures;

bool check(const char* name, HRESULT result) {
    if (SUCCEEDED(result)) return true;
    printf("%s=failed %08lx\n", name, result);
    failures++;
    return false;
}

double now() {
    LARGE_INTEGER unit, time;
    QueryPerformanceFrequency(&unit);
    QueryPerformanceCounter(&time);
    return double(time.QuadPart) / unit.QuadPart;
}

// How often work() can be done in a second. The first time is not counted: code is translated and shaders are prepared then.
template <typename Work>
double rate(Work work) {
    work();
    double start = now(), end = start;
    int times = 0;
    while (end - start < SECONDS) {
        work();
        times++;
        end = now();
    }
    return times / (end - start);
}

// Whole numbers, branches and reads all over a table, as in a game's own logic.
unsigned logic(unsigned seed) {
    static const std::vector<unsigned> table = [] {
        std::vector<unsigned> t(1 << 16);
        for (unsigned i = 0; i < t.size(); i++) t[i] = (i * 2654435761u) >> 7;
        return t;
    }();
    unsigned x = seed | 1, sum = 0;
    for (int i = 0; i < 1000000; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        unsigned v = table[x & 0xffff];
        if (v & 4) sum += v;
        else sum ^= v >> 3;
    }
    return sum;
}

// Four numbers at a time, as for movement and bones.
float vectors(float seed) {
    static float points[4096][4];
    float m[4][4] = {{seed, 0.1f, 0.2f, 0}, {0.3f, seed, 0.1f, 0}, {0.2f, 0.4f, seed, 0}, {1, 2, 3, 1}}, sum = 0;
    for (int round = 0; round < 25; round++)
        for (auto& p : points) {
            float r[4];
            for (int c = 0; c < 4; c++) r[c] = p[0] * m[0][c] + p[1] * m[1][c] + p[2] * m[2][c] + m[3][c];
            float length = 1 / sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + 1);
            for (int c = 0; c < 4; c++) p[c] = r[c] * length;
            sum += p[0];
        }
    return sum;
}

// Fills memory of the graphics chip one value at a time, as games write vertices, bones and colors.
constexpr UINT FILLED = 4 << 20;

void fill(void* memory) {
    auto values = static_cast<volatile unsigned*>(memory);
    for (UINT i = 0; i < FILLED / sizeof(*values); i++) values[i] = i;
}

// DirectX 12 lets games write into the chip's memory without any help, so that is all there is to measure.
void writing12() {
#ifdef _WIN64
    HMODULE library = LoadLibraryW(L"d3d12.dll");
    auto create = library ? reinterpret_cast<decltype(&D3D12CreateDevice)>(reinterpret_cast<void*>(GetProcAddress(library, "D3D12CreateDevice"))) : nullptr;
    ComPtr<ID3D12Device> device;
    if (!check("directx12", create ? create(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)) : E_NOINTERFACE)) return;
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
    D3D12_RESOURCE_DESC wanted{D3D12_RESOURCE_DIMENSION_BUFFER, 0, FILLED, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
    ComPtr<ID3D12Resource> buffer;
    void* memory = nullptr;
    if (!check("buffer12", device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &wanted, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buffer)))) return;
    if (!check("map12", buffer->Map(0, nullptr, &memory))) return;
    printf("writes12_mb=%.0f\n", 4 * rate([&] { fill(memory); }));
    fflush(stdout);
#endif
}

// Functions that differ from each other and have not run yet, as when a game reaches a new place. Translating them takes far
// longer than running them once.
template <unsigned N>
__declspec(noinline) unsigned fresh(unsigned x) {
    x = x * (2 * N + 2654435761u) + N;
    if (x & (N % 29 + 1)) x ^= x >> (N % 13 + 3);
    else x += N * 77;
    for (unsigned i = 0; i < 2; i++) x = (x << (N % 7 + 1)) - (x >> (N % 11 + 9)) + i * N;
    return x % (N + 3) ? x : ~x;
}

template <unsigned... N>
unsigned runFresh(unsigned x, std::integer_sequence<unsigned, N...>) {
    static unsigned (*const all[])(unsigned) = {fresh<N>...};
    for (auto one : all) x = one(x);
    return x;
}

volatile unsigned keepWhole;
volatile float keepReal;

void newCode() {
    constexpr unsigned COUNT = 6000;
    double start = now();
    keepWhole = runFresh(unsigned(GetTickCount()), std::make_integer_sequence<unsigned, COUNT>());
    printf("newcode=%.0f\n", COUNT / (now() - start));
    fflush(stdout);
}

void processor() {
    newCode();
    printf("logic=%.1f\n", rate([] { keepWhole = logic(7); }));
    printf("vectors=%.1f\n", rate([] { keepReal = vectors(0.9f); }));
    // Games hand work to threads all the time and wait for it.
    HANDLE go = CreateEventW(nullptr, FALSE, FALSE, nullptr), done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    volatile bool ends = false;
    std::thread other([&] {
        while (WaitForSingleObject(go, INFINITE) == WAIT_OBJECT_0 && !ends) SetEvent(done);
    });
    printf("handovers=%.0f\n", 100 * rate([&] {
        for (int i = 0; i < 100; i++) SignalObjectAndWait(go, done, INFINITE, FALSE);
    }));
    ends = true;
    SetEvent(go);
    other.join();
    std::vector<char> from(32 << 20, 1), to(32 << 20);
    printf("copies_mb=%.0f\n", 32 * rate([&] { memcpy(to.data(), from.data(), from.size()); }));
    fflush(stdout);
}

class Drawing {
public:
    bool prepare() {
        D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
        if (!check("directx11", D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context))) return false;
        D3D11_TEXTURE2D_DESC image{WIDTH, HEIGHT, 1, 1, DXGI_FORMAT_R11G11B10_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        if (!check("screen", device->CreateTexture2D(&image, nullptr, &screen))) return false;
        check("target", device->CreateRenderTargetView(screen.Get(), nullptr, &target));
        std::vector<UINT> pixels(PICTURE * PICTURE);
        for (UINT i = 0; i < pixels.size(); i++) pixels[i] = 0xff000000 | (i * 2654435761u >> 8);
        image = {PICTURE, PICTURE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        D3D11_SUBRESOURCE_DATA data{pixels.data(), PICTURE * 4, 0};
        for (auto& view : pictures) {
            ComPtr<ID3D11Texture2D> texture;
            if (!check("picture", device->CreateTexture2D(&image, &data, &texture))) return false;
            check("picture view", device->CreateShaderResourceView(texture.Get(), nullptr, &view));
            texture.As(&uploads);
        }
        upload = std::move(pixels);
        check("vertex shader", device->CreateVertexShader(g_vertex, sizeof(g_vertex), nullptr, &vertex));
        check("simple shader", device->CreatePixelShader(g_simple, sizeof(g_simple), nullptr, &simple));
        check("costly shader", device->CreatePixelShader(g_costly, sizeof(g_costly), nullptr, &costly));
        D3D11_BUFFER_DESC buffer{16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        check("constants", device->CreateBuffer(&buffer, nullptr, &constants));
        D3D11_SAMPLER_DESC sampling = CD3D11_SAMPLER_DESC(CD3D11_DEFAULT());
        sampling.AddressU = sampling.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        check("sampler", device->CreateSamplerState(&sampling, &sampler));
        CD3D11_BLEND_DESC adding(D3D11_DEFAULT);
        adding.RenderTarget[0].BlendEnable = TRUE;
        adding.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
        check("blending", device->CreateBlendState(&adding, &blend));
        CD3D11_RASTERIZER_DESC both(D3D11_DEFAULT);
        both.CullMode = D3D11_CULL_NONE;
        check("rasterizer", device->CreateRasterizerState(&both, &raster));
        D3D11_QUERY_DESC end{D3D11_QUERY_EVENT, 0};
        check("query", device->CreateQuery(&end, &finished));
        buffer = {FILLED, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
        check("vertices", device->CreateBuffer(&buffer, nullptr, &vertices));
        return !failures;
    }

    void measure() {
        // Small things, each with its own values and picture. The graphics chip has little to do.
        printf("draws=%.0f\n", 2000 * rate([&] {
            begin(simple.Get());
            for (int i = 0; i < 2000; i++) draw(float(i % 50) / 25 - 1, float(i / 50) / 20 - 1, 0.004f, i);
            wait();
        }));
        // Whole screens over each other. The processor has little to do.
        printf("pixels_m=%.0f\n", 8 * WIDTH * HEIGHT / 1e6 * rate([&] {
            begin(simple.Get());
            for (int i = 0; i < 8; i++) draw(0, 0, 1, i);
            wait();
        }));
        printf("lit_pixels_m=%.0f\n", 4 * WIDTH * HEIGHT / 1e6 * rate([&] {
            begin(costly.Get());
            for (int i = 0; i < 4; i++) draw(0, 0, 1, i);
            wait();
        }));
        printf("uploads_mb=%.0f\n", 16 * rate([&] {
            for (int i = 0; i < 16; i++) context->UpdateSubresource(uploads.Get(), 0, nullptr, upload.data(), PICTURE * 4, 0);
            wait();
        }));
        printf("writes_mb=%.0f\n", 4 * rate([&] {
            D3D11_MAPPED_SUBRESOURCE memory{};
            if (FAILED(context->Map(vertices.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &memory))) return;
            fill(memory.pData);
            context->Unmap(vertices.Get(), 0);
            wait();
        }));
        check("device at the end", device->GetDeviceRemovedReason());
        fflush(stdout);
    }

private:
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> screen, uploads;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> pictures[4];
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> simple, costly;
    ComPtr<ID3D11Buffer> constants, vertices;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11BlendState> blend;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Query> finished;
    std::vector<UINT> upload;

    void begin(ID3D11PixelShader* pixel) {
        const float black[4] = {};
        const D3D11_VIEWPORT area{0, 0, WIDTH, HEIGHT, 0, 1};
        context->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
        context->ClearRenderTargetView(target.Get(), black);
        context->OMSetBlendState(blend.Get(), nullptr, UINT_MAX);
        context->RSSetViewports(1, &area);
        context->RSSetState(raster.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetShader(vertex.Get(), nullptr, 0);
        context->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
        context->PSSetShader(pixel, nullptr, 0);
        context->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
        context->PSSetSamplers(0, 1, sampler.GetAddressOf());
    }

    void draw(float x, float y, float size, int number) {
        D3D11_MAPPED_SUBRESOURCE memory{};
        if (FAILED(context->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &memory))) return;
        const float values[4] = {x, y, size, 0.25f};
        memcpy(memory.pData, values, sizeof(values));
        context->Unmap(constants.Get(), 0);
        context->PSSetShaderResources(0, 1, pictures[number % 4].GetAddressOf());
        context->Draw(4, 0);
    }

    void wait() {
        context->End(finished.Get());
        BOOL done = FALSE;
        while (context->GetData(finished.Get(), &done, sizeof(done), 0) == S_FALSE) SwitchToThread();
    }
};

}  // namespace

// With an argument it only runs new code: once for each start, so that several starts can be compared.
int main(int count, char**) {
    printf("bits=%d\n", int(sizeof(void*) * 8));
    if (count > 1) {
        newCode();
        printf("result=ok\n");
        fflush(stdout);
        // The translator writes down what it keeps in a thread of low priority, and forgets the rest when the program ends.
        if (GetEnvironmentVariableA("FEX_DISKCACHE", nullptr, 0) > 1) Sleep(2000);
        return 0;
    }
    processor();
    Drawing drawing;
    if (drawing.prepare()) drawing.measure();
    writing12();
    printf("result=%s\n", failures ? "failed" : "ok");
    return failures ? 1 : 0;
}
