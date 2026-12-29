// Part of gfxtest64.exe: "gfxtest64.exe early". A game's picture has hundreds of small steps and thousands of small draws, each
// with its own constants. The app's graphics driver lets the chip work those out ahead also when a sampler is used
// (engine/turnip.py, PLAYCREST_EARLY). This measures both with a sampler and without one. The app runs it once for each
// way of the driver and compares how much the sampler costs, so it does not matter that the chip's clock changes in between.
#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <wrl/client.h>

namespace step_sampled {
#include "early_step_sampled.h"
}
namespace step_plain {
#include "early_step_plain.h"
}
namespace draw_sampled {
#include "early_draw_sampled.h"
}
namespace draw_plain {
#include "early_draw_plain.h"
}
namespace corners {
#include "early_corners.h"
}

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT STEPS = 300, DRAWS = 1200, ROUNDS = 14, EDGE = 512, FOUND = 65536;

struct Constants { float turn[6][16], move[8][4]; UINT which[4]; };

void need(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    printf("%s=failed %08lx\nresult=failed\n", what, result);
    fflush(stdout);
    ExitProcess(1);
}

}  // namespace

int testEarly(IDXGIAdapter1* adapter) {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
    need(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context), "directx11");

    ComPtr<ID3D11ComputeShader> steps[2];
    ComPtr<ID3D11PixelShader> draws[2];
    ComPtr<ID3D11VertexShader> corner;
    need(device->CreateComputeShader(step_plain::g_main, sizeof(step_plain::g_main), nullptr, &steps[0]), "shader");
    need(device->CreateComputeShader(step_sampled::g_main, sizeof(step_sampled::g_main), nullptr, &steps[1]), "shader");
    need(device->CreatePixelShader(draw_plain::g_main, sizeof(draw_plain::g_main), nullptr, &draws[0]), "shader");
    need(device->CreatePixelShader(draw_sampled::g_main, sizeof(draw_sampled::g_main), nullptr, &draws[1]), "shader");
    need(device->CreateVertexShader(corners::g_main, sizeof(corners::g_main), nullptr, &corner), "shader");

    // A texture without any order
    std::vector<UINT> texels(64 * 64);
    UINT random = 12345;
    for (UINT& texel : texels) texel = random = random * 1664525 + 1013904223;
    D3D11_TEXTURE2D_DESC picture{64, 64, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    D3D11_SUBRESOURCE_DATA contents{texels.data(), 256, 0};
    ComPtr<ID3D11Texture2D> texture, targets[2], copies[2];
    ComPtr<ID3D11ShaderResourceView> view;
    need(device->CreateTexture2D(&picture, &contents, &texture), "texture");
    need(device->CreateShaderResourceView(texture.Get(), nullptr, &view), "view");
    D3D11_SAMPLER_DESC nearest{};
    nearest.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    nearest.AddressU = nearest.AddressV = nearest.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ComPtr<ID3D11SamplerState> reader;
    need(device->CreateSamplerState(&nearest, &reader), "sampler");

    ComPtr<ID3D11Buffer> constants, found[2], readable[2];
    D3D11_BUFFER_DESC buffer{sizeof(Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    need(device->CreateBuffer(&buffer, nullptr, &constants), "buffer");
    ComPtr<ID3D11UnorderedAccessView> finds[2];
    ComPtr<ID3D11RenderTargetView> drawn[2];
    for (int way = 0; way < 2; way++) {
        const std::vector<UINT> empty(FOUND);
        const D3D11_SUBRESOURCE_DATA nothing{empty.data(), 0, 0};
        buffer = {FOUND * 4, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4};
        need(device->CreateBuffer(&buffer, &nothing, &found[way]), "buffer");
        need(device->CreateUnorderedAccessView(found[way].Get(), nullptr, &finds[way]), "view");
        buffer = {FOUND * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
        need(device->CreateBuffer(&buffer, nullptr, &readable[way]), "buffer");
        picture = {EDGE, EDGE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        need(device->CreateTexture2D(&picture, nullptr, &targets[way]), "texture");
        need(device->CreateRenderTargetView(targets[way].Get(), nullptr, &drawn[way]), "view");
        picture.Usage = D3D11_USAGE_STAGING;
        picture.BindFlags = 0;
        picture.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        need(device->CreateTexture2D(&picture, nullptr, &copies[way]), "texture");
    }

    Constants now{};
    const auto tell = [&](UINT which) {
        for (int m = 0; m < 6; m++) for (int i = 0; i < 16; i++) now.turn[m][i] = (i % 5 ? 0.02f : 0.9f) + 0.001f * float((which * 7 + m * 3 + i) % 50);
        for (int m = 0; m < 8; m++) for (int i = 0; i < 4; i++) now.move[m][i] = 0.01f * float((which * 3 + m * 5 + i) % 40);
        now.which[0] = which;
        D3D11_MAPPED_SUBRESOURCE place;
        need(context->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &place), "constants");
        memcpy(place.pData, &now, sizeof(now));
        context->Unmap(constants.Get(), 0);
    };

    const D3D11_VIEWPORT all{0, 0, float(EDGE), float(EDGE), 0, 1};
    context->RSSetViewports(1, &all);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    context->VSSetShader(corner.Get(), nullptr, 0);
    context->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->CSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->PSSetShaderResources(0, 1, view.GetAddressOf());
    context->CSSetShaderResources(0, 1, view.GetAddressOf());
    context->PSSetSamplers(0, 1, reader.GetAddressOf());
    context->CSSetSamplers(0, 1, reader.GetAddressOf());

    const auto use = [&](int way) {
        context->CSSetShader(steps[way].Get(), nullptr, 0);
        context->CSSetUnorderedAccessViews(0, 1, finds[way].GetAddressOf(), nullptr);
    };
    // Steps wait for each other because they write to the same buffer. One after the draws ends their pass, so that it is timed whole.
    const auto run = [&](int part) {
        const int way = part & 1;
        use(way);
        if (part < 2) {
            for (UINT i = 0; i < STEPS; i++) { tell(i); context->Dispatch(4, 4, 1); }
            return;
        }
        const float black[4]{};
        context->ClearRenderTargetView(drawn[way].Get(), black);
        context->OMSetRenderTargets(1, drawn[way].GetAddressOf(), nullptr);
        context->PSSetShader(draws[way].Get(), nullptr, 0);
        for (UINT i = 0; i < DRAWS; i++) { tell(i); context->Draw(4, 0); }
        context->OMSetRenderTargets(0, nullptr, nullptr);
        tell(0);
        context->Dispatch(4, 4, 1);
    };

    // Shaders are finished in the background, and a slower one is used until then.
    for (int part = 0; part < 4; part++) run(part);
    context->Flush();
    Sleep(1500);

    ComPtr<ID3D11Query> whole, times[ROUNDS * 4 + 1];
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    need(device->CreateQuery(&query, &whole), "query");
    query.Query = D3D11_QUERY_TIMESTAMP;
    for (auto& time : times) need(device->CreateQuery(&query, &time), "query");
    context->Begin(whole.Get());
    context->End(times[0].Get());
    for (UINT i = 0; i < ROUNDS * 4; i++) {
        run(i % 4);
        context->End(times[i + 1].Get());
    }
    context->End(whole.Get());
    context->Flush();
    HRESULT result;
    UINT64 at[ROUNDS * 4 + 1];
    for (UINT i = 0; i <= ROUNDS * 4; i++) {
        while ((result = context->GetData(times[i].Get(), &at[i], sizeof(at[i]), 0)) == S_FALSE) Sleep(1);
        need(result, "time");
    }
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
    while ((result = context->GetData(whole.Get(), &clock, sizeof(clock), 0)) == S_FALSE) Sleep(1);
    need(result, "time");
    double middle[4];
    for (int part = 0; part < 4; part++) {
        std::vector<double> taken;
        for (UINT round = 1; round < ROUNDS; round++) taken.push_back(double(at[round * 4 + part + 1] - at[round * 4 + part]));
        std::sort(taken.begin(), taken.end());
        middle[part] = taken[taken.size() / 2] * 1e6 / double(clock.Frequency) / (part < 2 ? STEPS : DRAWS);
    }
    printf("early: step %.3f with a sampler %.3f draw %.3f with a sampler %.3f\n", middle[0], middle[1], middle[2], middle[3]);

    // Both ways read the same texels, so their results are the same.
    UINT different = 0, filled = 0;
    D3D11_MAPPED_SUBRESOURCE places[2];
    for (int way = 0; way < 2; way++) {
        context->CopyResource(readable[way].Get(), found[way].Get());
        context->CopyResource(copies[way].Get(), targets[way].Get());
    }
    for (int way = 0; way < 2; way++) need(context->Map(readable[way].Get(), 0, D3D11_MAP_READ, 0, &places[way]), "result");
    const auto compare = [&](const BYTE* one, const BYTE* two, UINT bytes) {
        for (UINT i = 0; i < bytes; i++) {
            different += abs(int(one[i]) - int(two[i])) > 1;
            filled += one[i] != 0;
        }
    };
    compare(static_cast<BYTE*>(places[0].pData), static_cast<BYTE*>(places[1].pData), FOUND * 4);
    for (int way = 0; way < 2; way++) need(context->Map(copies[way].Get(), 0, D3D11_MAP_READ, 0, &places[way]), "result");
    for (UINT y = 0; y < EDGE; y++) {
        compare(static_cast<BYTE*>(places[0].pData) + y * places[0].RowPitch, static_cast<BYTE*>(places[1].pData) + y * places[1].RowPitch, EDGE * 4);
    }
    printf("early: compared %u bytes, %u of them filled, %u different\n", FOUND * 4 + EDGE * EDGE * 4, filled, different);
    // 1200 squares of 64 pixels, and 64 steps with 1024 numbers
    return int(different) + (filled < 1200 * 64 * 4 * 9 / 10);
}
