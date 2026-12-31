// A 64-bit Windows program that draws with DirectX 11 or DirectX 12 the way newer games do: shaders, a
// compressed texture, a depth buffer and a calculation on the graphics chip. It reads its picture back to check it.
// Run: gfxtest64.exe 11    or    gfxtest64.exe 12    or    gfxtest64.exe textures (see textures.cpp)    or    later (later.cpp)    or    fewer (fewer.cpp)
// A number after 11 or 12: for how many seconds.
// Prints key=value lines; the last one is result=ok or result=failed.
#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <wrl/client.h>

namespace fxc {
#include "vertex11.h"
#include "pixel11.h"
#include "compute11.h"
}
namespace dxc {
#include "vertex12.h"
#include "pixel12.h"
#include "compute12.h"
}

using Microsoft::WRL::ComPtr;

int testPace(IDXGIAdapter1* adapter, const char* ways);
int testAlone(IDXGIAdapter1* adapter, const char* without);  // pace.cpp
int testTextures(IDXGIAdapter1* adapter);
int testLater(IDXGIAdapter1* adapter, bool onlyTouched);
int testFewer(IDXGIAdapter1* adapter, const char* what);

namespace {

constexpr UINT WIDTH = 800, HEIGHT = 600, NUMBERS = 1024, BUFFERS = 3;
constexpr DXGI_FORMAT PIXELS = DXGI_FORMAT_R8G8B8A8_UNORM, DEPTH = DXGI_FORMAT_D32_FLOAT;
constexpr float BLUE[] = {16 / 255.f, 32 / 255.f, 64 / 255.f, 1};

int failures;
double duration = 6;

bool check(const char* name, HRESULT result) {
    if (SUCCEEDED(result)) printf("%s=ok\n", name);
    else printf("%s=failed %08lx\n", name, result);
    fflush(stdout);
    if (FAILED(result)) failures++;
    return SUCCEEDED(result);
}

struct Corner { float x, y, z; UINT color; float u, v; };

// A colorful triangle, and in front of it a rectangle. The rectangle is drawn first, so the triangle must stay behind it.
const Corner CORNERS[] = {
    {-0.25f, 0.25f, 0.1f, 0xffffffff, 0, 0},  {0.25f, 0.25f, 0.1f, 0xffffffff, 1, 0},
    {-0.25f, -0.25f, 0.1f, 0xffffffff, 0, 1}, {0.25f, -0.25f, 0.1f, 0xffffffff, 1, 1},
    {0, 0.8f, 0.2f, 0xff4040ff, 0, 0},        {0.7f, -0.4f, 0.2f, 0xff40ff40, 1, 0},
    {-0.7f, -0.4f, 0.2f, 0xffff6040, 0, 1},
};

// 4x4 pixels of one color, compressed as BC1: white and orange.
const UINT BLOCKS[2][2] = {{0x0000ffff, 0}, {0x0000fd20, 0}};

void turnAt(double seconds, float (&turn)[4]) {
    turn[0] = cosf(float(seconds));
    turn[1] = sinf(float(seconds));
    turn[2] = float(HEIGHT) / WIDTH;
    turn[3] = 0;
}

bool nearColor(UINT color, int r, int g, int b) {
    return abs(int(color & 255) - r) < 12 && abs(int(color >> 8 & 255) - g) < 12 && abs(int(color >> 16 & 255) - b) < 12;
}

void checkPicture(const BYTE* pixels, size_t row) {
    UINT middle, corner;
    memcpy(&middle, pixels + HEIGHT / 2 * row + WIDTH / 2 * 4, 4);
    memcpy(&corner, pixels + 8 * row + 8 * 4, 4);
    printf("middle=%08x corner=%08x\n", middle, corner);
    check("middle color", nearColor(middle, 255, 165, 0) ? S_OK : E_FAIL);
    check("corner color", nearColor(corner, 16, 32, 64) ? S_OK : E_FAIL);
}

void checkNumbers(const UINT* numbers) {
    UINT good = 0;
    for (UINT i = 0; i < NUMBERS; i++) good += numbers[i] == i * i + 7;
    check("calculation", good == NUMBERS ? S_OK : E_FAIL);
}

double now() {
    LARGE_INTEGER unit, time;
    QueryPerformanceFrequency(&unit);
    QueryPerformanceCounter(&time);
    return double(time.QuadPart) / unit.QuadPart;
}

// Calls draw(seconds, number) until the time is over or it fails. A phone that is busy with something else at that moment gets
// longer for the first pictures, because this is about whether they are right and not about how fast they come. On 2026-12-30
// a slow moment made the app give up everything that is new in its graphics driver.
template <typename Draw>
void run(Draw draw) {
    double start = now(), seconds = 0;
    int frames = 0;
    HRESULT result = S_OK;
    while ((seconds < duration || (frames < 11 && seconds < 25)) && SUCCEEDED(result)) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
        result = draw(seconds, ++frames);
        seconds = now() - start;
    }
    check("drawing", result);
    check("pictures", frames >= 10 ? S_OK : E_FAIL);
    printf("frames=%d fps=%.1f\n", frames, frames / seconds);
}

DXGI_SWAP_CHAIN_DESC1 screen() {
    DXGI_SWAP_CHAIN_DESC1 about{};
    about.Width = WIDTH;
    about.Height = HEIGHT;
    about.Format = PIXELS;
    about.SampleDesc.Count = 1;
    about.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    about.BufferCount = BUFFERS;
    about.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    return about;
}

void test11(HWND window, IDXGIFactory4* factory, IDXGIAdapter1* adapter) {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL level{};
    const D3D_FEATURE_LEVEL wanted[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    if (!check("directx11", D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, wanted, 2, D3D11_SDK_VERSION, &device, &level, &context))) return;
    printf("feature level: %x\n", level);

    ComPtr<ID3D11Buffer> numbers, readable;
    ComPtr<ID3D11UnorderedAccessView> numbersView;
    ComPtr<ID3D11ComputeShader> compute;
    D3D11_BUFFER_DESC buffer{NUMBERS * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4};
    check("number buffer", device->CreateBuffer(&buffer, nullptr, &numbers));
    check("number view", device->CreateUnorderedAccessView(numbers.Get(), nullptr, &numbersView));
    buffer = {NUMBERS * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
    check("readable buffer", device->CreateBuffer(&buffer, nullptr, &readable));
    check("compute shader", device->CreateComputeShader(fxc::g_compute, sizeof(fxc::g_compute), nullptr, &compute));
    if (failures) return;
    context->CSSetShader(compute.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(0, 1, numbersView.GetAddressOf(), nullptr);
    context->Dispatch(NUMBERS / 64, 1, 1);
    context->CopyResource(readable.Get(), numbers.Get());
    D3D11_MAPPED_SUBRESOURCE seen{};
    if (check("read numbers", context->Map(readable.Get(), 0, D3D11_MAP_READ, 0, &seen))) {
        checkNumbers(static_cast<const UINT*>(seen.pData));
        context->Unmap(readable.Get(), 0);
    }

    ComPtr<IDXGISwapChain1> chain;
    DXGI_SWAP_CHAIN_DESC1 about = screen();
    if (!check("swap chain", factory->CreateSwapChainForHwnd(device.Get(), window, &about, nullptr, nullptr, &chain))) return;
    ComPtr<ID3D11Texture2D> back, depth, textures[2], copy;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11DepthStencilView> depthView;
    ComPtr<ID3D11ShaderResourceView> views[2];
    check("back buffer", chain->GetBuffer(0, IID_PPV_ARGS(&back)));
    if (failures) return;
    check("target", device->CreateRenderTargetView(back.Get(), nullptr, &target));
    D3D11_TEXTURE2D_DESC image{WIDTH, HEIGHT, 1, 1, DEPTH, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0};
    check("depth buffer", device->CreateTexture2D(&image, nullptr, &depth));
    if (failures) return;
    check("depth view", device->CreateDepthStencilView(depth.Get(), nullptr, &depthView));
    image = {WIDTH, HEIGHT, 1, 1, PIXELS, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
    check("readable picture", device->CreateTexture2D(&image, nullptr, &copy));
    for (int i = 0; i < 2; i++) {
        image = {4, 4, 1, 1, DXGI_FORMAT_BC1_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
        D3D11_SUBRESOURCE_DATA data{BLOCKS[i], 8, 0};
        if (check("texture", device->CreateTexture2D(&image, &data, &textures[i])))
            check("texture view", device->CreateShaderResourceView(textures[i].Get(), nullptr, &views[i]));
    }

    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> corners, turn;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11RasterizerState> raster;
    const D3D11_INPUT_ELEMENT_DESC parts[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    check("vertex shader", device->CreateVertexShader(fxc::g_vertex, sizeof(fxc::g_vertex), nullptr, &vertex));
    check("pixel shader", device->CreatePixelShader(fxc::g_pixel, sizeof(fxc::g_pixel), nullptr, &pixel));
    check("layout", device->CreateInputLayout(parts, 3, fxc::g_vertex, sizeof(fxc::g_vertex), &layout));
    D3D11_SUBRESOURCE_DATA data{CORNERS, 0, 0};
    buffer = {sizeof(CORNERS), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER, 0, 0, 0};
    check("corners", device->CreateBuffer(&buffer, &data, &corners));
    buffer = {16, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    check("constants", device->CreateBuffer(&buffer, nullptr, &turn));
    D3D11_SAMPLER_DESC sampling = CD3D11_SAMPLER_DESC(CD3D11_DEFAULT());
    check("sampler", device->CreateSamplerState(&sampling, &sampler));
    CD3D11_RASTERIZER_DESC both(D3D11_FILL_SOLID, D3D11_CULL_NONE, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE);
    check("rasterizer", device->CreateRasterizerState(&both, &raster));
    if (failures) return;

    run([&](double seconds, int number) {
        D3D11_MAPPED_SUBRESOURCE constants{};
        HRESULT result = context->Map(turn.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &constants);
        if (FAILED(result)) return result;
        turnAt(seconds, *static_cast<float(*)[4]>(constants.pData));
        context->Unmap(turn.Get(), 0);
        context->OMSetRenderTargets(1, target.GetAddressOf(), depthView.Get());
        context->ClearRenderTargetView(target.Get(), BLUE);
        context->ClearDepthStencilView(depthView.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        const D3D11_VIEWPORT area{0, 0, WIDTH, HEIGHT, 0, 1};
        const UINT stride = sizeof(Corner), offset = 0;
        context->RSSetViewports(1, &area);
        context->RSSetState(raster.Get());
        context->IASetInputLayout(layout.Get());
        context->IASetVertexBuffers(0, 1, corners.GetAddressOf(), &stride, &offset);
        context->VSSetShader(vertex.Get(), nullptr, 0);
        context->VSSetConstantBuffers(0, 1, turn.GetAddressOf());
        context->PSSetShader(pixel.Get(), nullptr, 0);
        context->PSSetSamplers(0, 1, sampler.GetAddressOf());
        context->PSSetShaderResources(0, 1, views[1].GetAddressOf());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->Draw(4, 0);
        context->PSSetShaderResources(0, 1, views[0].GetAddressOf());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->Draw(3, 4);
        if (number == 10) {
            context->CopyResource(copy.Get(), back.Get());
            D3D11_MAPPED_SUBRESOURCE pixels{};
            if (check("read back", context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &pixels))) {
                checkPicture(static_cast<const BYTE*>(pixels.pData), pixels.RowPitch);
                context->Unmap(copy.Get(), 0);
            }
        }
        return chain->Present(1, 0);
    });
}

D3D12_RESOURCE_BARRIER change(ID3D12Resource* what, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition = {what, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
    return barrier;
}

class Test12 {
public:
    void go(HWND window, IDXGIFactory4* factory, IDXGIAdapter1* adapter) {
        if (!check("directx12", D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) return;
        describe();
        D3D12_COMMAND_QUEUE_DESC direct{};
        if (!check("queue", device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue)))) return;
        check("fence", device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        for (auto& allocator : allocators)
            check("allocator", device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
        if (failures) return;
        check("commands", device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators[0].Get(), nullptr, IID_PPV_ARGS(&list)));
        if (failures || !makePipelines() || !makeResources()) return;

        ComPtr<IDXGISwapChain1> first;
        DXGI_SWAP_CHAIN_DESC1 about = screen();
        if (!check("swap chain", factory->CreateSwapChainForHwnd(queue.Get(), window, &about, nullptr, nullptr, &first))) return;
        if (!check("newer swap chain", first.As(&chain))) return;
        auto place = targets->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < BUFFERS; i++) {
            if (!check("back buffer", chain->GetBuffer(i, IID_PPV_ARGS(&backs[i])))) return;
            device->CreateRenderTargetView(backs[i].Get(), nullptr, place);
            place.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        }
        run([&](double seconds, int number) { return draw(seconds, number); });
        check("wait for the end", finish());
    }

private:
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocators[BUFFERS];
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<IDXGISwapChain3> chain;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> drawing, computing;
    ComPtr<ID3D12DescriptorHeap> targets, depths, views;
    ComPtr<ID3D12Resource> backs[BUFFERS], depth, corners, textures[2], uploads, numbers, readable;
    HANDLE event = nullptr;
    UINT64 last = 0, done[BUFFERS] = {};

    void describe() {
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1, D3D_FEATURE_LEVEL_12_2};
        D3D12_FEATURE_DATA_FEATURE_LEVELS level{ARRAYSIZE(levels), levels, {}};
        device->CheckFeatureSupport(D3D12_FEATURE_FEATURE_LEVELS, &level, sizeof(level));
        D3D12_FEATURE_DATA_SHADER_MODEL model{D3D_SHADER_MODEL_6_6};
        device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model));
        D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
        device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options));
        printf("feature level: %x, shader model: %x, binding tier: %d, tiled resources: %d, heaps: %d, typed reads: %d\n",
               level.MaxSupportedFeatureLevel, model.HighestShaderModel, options.ResourceBindingTier, options.TiledResourcesTier,
               options.ResourceHeapTier, options.TypedUAVLoadAdditionalFormats);
    }

    HRESULT finish() {
        HRESULT result = queue->Signal(fence.Get(), ++last);
        if (SUCCEEDED(result) && fence->GetCompletedValue() < last) result = fence->SetEventOnCompletion(last, event);
        else if (SUCCEEDED(result)) return S_OK;
        return SUCCEEDED(result) && WaitForSingleObject(event, 20000) != WAIT_OBJECT_0 ? E_FAIL : result;
    }

    // Sends what was written so far and waits for its end.
    HRESULT submit() {
        HRESULT result = list->Close();
        if (FAILED(result)) return result;
        ID3D12CommandList* lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        return finish();
    }

    bool makePipelines() {
        D3D12_DESCRIPTOR_RANGE texture{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants = {0, 0, 4};
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable = {1, &texture};
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        D3D12_ROOT_SIGNATURE_DESC about{3, parameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
        ComPtr<ID3DBlob> bytes, error;
        if (!check("root signature text", D3D12SerializeRootSignature(&about, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, &error))) return false;
        if (!check("root signature", device->CreateRootSignature(0, bytes->GetBufferPointer(), bytes->GetBufferSize(), IID_PPV_ARGS(&root)))) return false;

        const D3D12_INPUT_ELEMENT_DESC parts[] = {
            {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        };
        D3D12_GRAPHICS_PIPELINE_STATE_DESC draws{};
        draws.pRootSignature = root.Get();
        draws.VS = {dxc::g_vertex, sizeof(dxc::g_vertex)};
        draws.PS = {dxc::g_pixel, sizeof(dxc::g_pixel)};
        draws.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        draws.SampleMask = UINT_MAX;
        draws.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        draws.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        draws.RasterizerState.DepthClipEnable = TRUE;
        draws.DepthStencilState.DepthEnable = TRUE;
        draws.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
        draws.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
        draws.InputLayout = {parts, 3};
        draws.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        draws.NumRenderTargets = 1;
        draws.RTVFormats[0] = PIXELS;
        draws.DSVFormat = DEPTH;
        draws.SampleDesc.Count = 1;
        check("drawing pipeline", device->CreateGraphicsPipelineState(&draws, IID_PPV_ARGS(&drawing)));
        D3D12_COMPUTE_PIPELINE_STATE_DESC computes{};
        computes.pRootSignature = root.Get();
        computes.CS = {dxc::g_compute, sizeof(dxc::g_compute)};
        check("compute pipeline", device->CreateComputePipelineState(&computes, IID_PPV_ARGS(&computing)));
        return !failures;
    }

    HRESULT buffer(UINT64 size, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags, ComPtr<ID3D12Resource>& out) {
        D3D12_HEAP_PROPERTIES heap{type};
        D3D12_RESOURCE_DESC about{D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags};
        return device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &about, state, nullptr, IID_PPV_ARGS(&out));
    }

    HRESULT heap(D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count, D3D12_DESCRIPTOR_HEAP_FLAGS flags, ComPtr<ID3D12DescriptorHeap>& out) {
        D3D12_DESCRIPTOR_HEAP_DESC about{type, count, flags};
        return device->CreateDescriptorHeap(&about, IID_PPV_ARGS(&out));
    }

    bool makeResources() {
        const auto none = D3D12_RESOURCE_FLAG_NONE;
        check("target heap", heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, BUFFERS, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, targets));
        check("depth heap", heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, depths));
        check("view heap", heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, views));
        check("corners", buffer(sizeof(CORNERS), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, none, corners));
        check("uploads", buffer(1024, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, none, uploads));
        check("number buffer", buffer(NUMBERS * 4, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, numbers));
        // Holds the numbers first and later the picture.
        check("readable buffer", buffer(row() * HEIGHT, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, none, readable));
        D3D12_HEAP_PROPERTIES fast{D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC image{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, WIDTH, HEIGHT, 1, 1, DEPTH, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL};
        D3D12_CLEAR_VALUE empty{DEPTH};
        empty.DepthStencil.Depth = 1;
        check("depth buffer", device->CreateCommittedResource(&fast, D3D12_HEAP_FLAG_NONE, &image, D3D12_RESOURCE_STATE_DEPTH_WRITE, &empty, IID_PPV_ARGS(&depth)));
        if (failures) return false;
        device->CreateDepthStencilView(depth.Get(), nullptr, depths->GetCPUDescriptorHandleForHeapStart());

        void* memory = nullptr;
        if (!check("write corners", corners->Map(0, nullptr, &memory))) return false;
        memcpy(memory, CORNERS, sizeof(CORNERS));
        corners->Unmap(0, nullptr);
        if (!check("write textures", uploads->Map(0, nullptr, &memory))) return false;
        for (int i = 0; i < 2; i++) memcpy(static_cast<BYTE*>(memory) + 512 * i, BLOCKS[i], 8);
        uploads->Unmap(0, nullptr);
        auto place = views->GetCPUDescriptorHandleForHeapStart();
        for (int i = 0; i < 2; i++) {
            image = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 4, 4, 1, 1, DXGI_FORMAT_BC1_UNORM, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, none};
            if (!check("texture", device->CreateCommittedResource(&fast, D3D12_HEAP_FLAG_NONE, &image, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&textures[i])))) return false;
            D3D12_TEXTURE_COPY_LOCATION to{textures[i].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, from{uploads.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
            to.SubresourceIndex = 0;
            from.PlacedFootprint = {UINT64(512 * i), {DXGI_FORMAT_BC1_UNORM, 4, 4, 1, D3D12_TEXTURE_DATA_PITCH_ALIGNMENT}};
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            auto barrier = change(textures[i].Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            list->ResourceBarrier(1, &barrier);
            device->CreateShaderResourceView(textures[i].Get(), nullptr, place);
            place.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }

        list->SetComputeRootSignature(root.Get());
        list->SetPipelineState(computing.Get());
        list->SetComputeRootUnorderedAccessView(2, numbers->GetGPUVirtualAddress());
        list->Dispatch(NUMBERS / 64, 1, 1);
        auto barrier = change(numbers.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->ResourceBarrier(1, &barrier);
        list->CopyBufferRegion(readable.Get(), 0, numbers.Get(), 0, NUMBERS * 4);
        if (!check("first work", submit())) return false;
        if (check("read numbers", readable->Map(0, nullptr, &memory))) {
            checkNumbers(static_cast<const UINT*>(memory));
            readable->Unmap(0, nullptr);
        }
        return !failures;
    }

    static constexpr UINT row() { return (WIDTH * 4 + 255) / 256 * 256; }

    HRESULT draw(double seconds, int number) {
        UINT index = chain->GetCurrentBackBufferIndex();
        // The graphics chip may still draw the picture that used this buffer last.
        if (fence->GetCompletedValue() < done[index]) {
            HRESULT result = fence->SetEventOnCompletion(done[index], event);
            if (FAILED(result)) return result;
            if (WaitForSingleObject(event, 20000) != WAIT_OBJECT_0) return E_FAIL;
        }
        HRESULT result = allocators[index]->Reset();
        if (SUCCEEDED(result)) result = list->Reset(allocators[index].Get(), drawing.Get());
        if (FAILED(result)) return result;
        auto barrier = change(backs[index].Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ResourceBarrier(1, &barrier);
        auto target = targets->GetCPUDescriptorHandleForHeapStart(), depthPlace = depths->GetCPUDescriptorHandleForHeapStart();
        target.ptr += SIZE_T(index) * device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        list->OMSetRenderTargets(1, &target, FALSE, &depthPlace);
        list->ClearRenderTargetView(target, BLUE, 0, nullptr);
        list->ClearDepthStencilView(depthPlace, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
        const D3D12_VIEWPORT area{0, 0, WIDTH, HEIGHT, 0, 1};
        const D3D12_RECT inside{0, 0, WIDTH, HEIGHT};
        list->RSSetViewports(1, &area);
        list->RSSetScissorRects(1, &inside);
        ID3D12DescriptorHeap* heaps[] = {views.Get()};
        list->SetDescriptorHeaps(1, heaps);
        list->SetGraphicsRootSignature(root.Get());
        float turn[4];
        turnAt(seconds, turn);
        list->SetGraphicsRoot32BitConstants(0, 4, turn, 0);
        D3D12_VERTEX_BUFFER_VIEW points{corners->GetGPUVirtualAddress(), sizeof(CORNERS), sizeof(Corner)};
        list->IASetVertexBuffers(0, 1, &points);
        auto white = views->GetGPUDescriptorHandleForHeapStart(), orange = white;
        orange.ptr += device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        list->SetGraphicsRootDescriptorTable(1, orange);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        list->DrawInstanced(4, 1, 0, 0);
        list->SetGraphicsRootDescriptorTable(1, white);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 4, 0);
        auto state = D3D12_RESOURCE_STATE_RENDER_TARGET;
        if (number == 10) {
            barrier = change(backs[index].Get(), state, D3D12_RESOURCE_STATE_COPY_SOURCE);
            state = D3D12_RESOURCE_STATE_COPY_SOURCE;
            list->ResourceBarrier(1, &barrier);
            D3D12_TEXTURE_COPY_LOCATION to{readable.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}, from{backs[index].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
            to.PlacedFootprint = {0, {PIXELS, WIDTH, HEIGHT, 1, row()}};
            from.SubresourceIndex = 0;
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        barrier = change(backs[index].Get(), state, D3D12_RESOURCE_STATE_PRESENT);
        list->ResourceBarrier(1, &barrier);
        if (number == 10) {
            result = submit();
            void* memory = nullptr;
            if (SUCCEEDED(result) && check("read back", readable->Map(0, nullptr, &memory))) {
                checkPicture(static_cast<const BYTE*>(memory), row());
                readable->Unmap(0, nullptr);
            }
        } else {
            result = list->Close();
            ID3D12CommandList* lists[] = {list.Get()};
            if (SUCCEEDED(result)) queue->ExecuteCommandLists(1, lists);
        }
        if (SUCCEEDED(result)) result = chain->Present(1, 0);
        if (SUCCEEDED(result)) result = queue->Signal(fence.Get(), done[index] = ++last);
        return result;
    }
};

/**
 * What a game is told about the screens before it opens its window. It first asks how many sizes there are, and then for them.
 * Only told and never a failure, because the app chooses its graphics driver by this program, which has no part in the screens.
 */
void tellScreens(IDXGIAdapter1* adapter) {
    auto check = [](const char* what, HRESULT result) {
        if (FAILED(result)) printf("not told: %s, error %#lx\n", what, static_cast<unsigned long>(result));
        return SUCCEEDED(result);
    };
    ComPtr<IDXGIOutput> output;
    UINT found = 0;
    for (; SUCCEEDED(adapter->EnumOutputs(found, output.ReleaseAndGetAddressOf())); found++) {
        DXGI_OUTPUT_DESC about{};
        UINT count = 0;
        const DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM;
        if (!check("screen", output->GetDesc(&about)) || !check("number of sizes", output->GetDisplayModeList(format, 0, &count, nullptr))) return;
        std::vector<DXGI_MODE_DESC> sizes(count);
        if (!check("sizes", count ? output->GetDisplayModeList(format, 0, &count, sizes.data()) : E_FAIL)) return;
        DXGI_MODE_DESC wanted = sizes.back(), nearest{};
        if (!check("nearest size", output->FindClosestMatchingMode(&wanted, &nearest, nullptr))) return;
        printf("screen %u: %ls, %ldx%ld, %u sizes up to %ux%u at %u Hz\n", found, about.DeviceName, about.DesktopCoordinates.right - about.DesktopCoordinates.left,
               about.DesktopCoordinates.bottom - about.DesktopCoordinates.top, count, nearest.Width, nearest.Height,
               nearest.RefreshRate.Denominator ? nearest.RefreshRate.Numerator / nearest.RefreshRate.Denominator : 0);
    }
    check("a screen of this card", found ? S_OK : DXGI_ERROR_NOT_FOUND);
}

}  // namespace

int main(int count, char** words) {
    bool twelve = count > 1 && !strcmp(words[1], "12"), textures = count > 1 && !strcmp(words[1], "textures");
    const bool pace = count > 1 && !strcmp(words[1], "pace"), later = count > 1 && !strcmp(words[1], "later"), fewer = count > 1 && !strcmp(words[1], "fewer");
    if (count > 2) duration = atof(words[2]);
    printf("screen=%dx%d\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    WNDCLASSW about{};
    about.lpfnWndProc = DefWindowProcW;
    about.hInstance = GetModuleHandleW(nullptr);
    about.lpszClassName = L"gfxtest64";
    RegisterClassW(&about);
    HWND window = CreateWindowExW(0, about.lpszClassName, L"Playcrest", WS_POPUP | WS_VISIBLE, 0, 0, WIDTH, HEIGHT, nullptr, nullptr, about.hInstance, nullptr);
    check("window", window ? S_OK : E_FAIL);
    SetForegroundWindow(window);

    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> adapter;
    if (check("dxgi", CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))) && check("adapter", factory->EnumAdapters1(0, &adapter))) {
        DXGI_ADAPTER_DESC1 card{};
        adapter->GetDesc1(&card);
        printf("adapter name: %ls, video memory: %llu MB\n", card.Description, static_cast<unsigned long long>(card.DedicatedVideoMemory >> 20));
        if (!textures && !pace && !later && !fewer) tellScreens(adapter.Get());
        fflush(stdout);
        if (textures) failures += testTextures(adapter.Get());
        else if (fewer) failures += testFewer(adapter.Get(), count > 2 ? words[2] : "");
        else if (later) failures += testLater(adapter.Get(), count > 2 && !strcmp(words[2], "touched"));
        else if (pace && count > 2 && !strcmp(words[2], "alone")) failures += testAlone(adapter.Get(), count > 3 ? words[3] : nullptr);
        else if (pace) failures += testPace(adapter.Get(), count > 2 ? words[2] : nullptr);
        else if (twelve) Test12().go(window, factory.Get(), adapter.Get());
        else test11(window, factory.Get(), adapter.Get());
    }
    printf("result=%s\n", failures ? "failed" : "ok");
    return failures ? 1 : 0;
}
