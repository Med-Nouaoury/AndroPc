// Part of gfxtest64.exe: "gfxtest64.exe pace". The app's own graphics driver does some things in another way than Mesa's
// (engine/turnip.py), and which one is faster only a phone can tell. With PLAYCREST_TRY the driver gives every second device
// of a program the old way. So this makes two, lets them do the same work in turns, and compares the chip's time. Because they
// take turns, it does not matter that the chip's clock changes with the heat. Both have to draw exactly the same.
#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <memory>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <wrl/client.h>

namespace step {
#include "pace_step.h"
}
namespace fog {
#include "pace_fog.h"
}
namespace picture {
#include "pace_picture.h"
}
namespace room {
#include "pace_room.h"
}
namespace mesh {
#include "pace_mesh.h"
}
namespace layers {
#include "pace_layers.h"
}
namespace corners {
#include "pace_corners.h"
}
namespace thing {
#include "pace_thing.h"
}

using Microsoft::WRL::ComPtr;

namespace {

// The last one is SHADOWS and WHOLE right after each other. Neither needs the other, so a chip can do both at the same time.
enum Part { PICTURES, SHADOWS, TEXTURES, ROOMS, STEPS, FOG, WHOLE, DRAWS, TOGETHER, PARTS };
const char* const NAMES[] = {"pictures", "shadows", "textures", "rooms", "steps", "fog", "whole", "draws", "together"};
// How often the work of a part is done, for the time of one of them.
constexpr UINT STEPS_IN = 128, FOGS_IN = 64, DRAWS_IN = 1000, COUNTS[] = {12, 100, 4, 4, STEPS_IN, FOGS_IN, 1, DRAWS_IN, 1};
constexpr UINT ROUNDS = 16, WIDTH = 1066, HEIGHT = 600, SHADOW = 512, BIG = 2048, SIDE = 64, FOUND = 64 * 10240, SETS = 4;

struct Constants { float turn[6][16], move[8][4]; UINT which[4]; };
struct Corner { float at[3], where[2]; };

void need(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    printf("%s=failed %08lx\nresult=failed\n", what, result);
    fflush(stdout);
    ExitProcess(1);
}

// Everything on one device, the same for both.
struct Side {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11ComputeShader> step, fog, picture, room;
    ComPtr<ID3D11VertexShader> mesh, corners;
    ComPtr<ID3D11PixelShader> layers, thing;
    ComPtr<ID3D11InputLayout> input;
    ComPtr<ID3D11SamplerState> reader;
    ComPtr<ID3D11Buffer> constants, vertices, indices, found, foundInFog, foundInPicture;
    ComPtr<ID3D11UnorderedAccessView> finds, findsInFog, findsInPicture, roomsIn[2];
    ComPtr<ID3D11Texture2D> targets[4], depth, shadow, tiles;
    ComPtr<ID3D11Texture3D> rooms[2];
    ComPtr<ID3D11RenderTargetView> drawn[4], drawnTiles;
    ComPtr<ID3D11DepthStencilView> depthView, shadowView;
    ComPtr<ID3D11ShaderResourceView> big, little[SETS], roomsOut[2];
    ComPtr<ID3D11Query> whole, times[ROUNDS * PARTS * 2];
    double taken[PARTS], processor[PARTS];  // millionths of a second for one of a part's things

    void make(IDXGIAdapter1* adapter);
    void tell(UINT which);
    void work(Part part);
    std::vector<BYTE> read(ID3D11Resource* from);
    void buffer(UINT bytes, UINT bind, UINT flags, UINT stride, const void* contents, ComPtr<ID3D11Buffer>& into) {
        const bool written = bind == D3D11_BIND_CONSTANT_BUFFER;
        const D3D11_BUFFER_DESC about{bytes, written ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_DEFAULT, bind, written ? D3D11_CPU_ACCESS_WRITE : 0u, flags, stride};
        const D3D11_SUBRESOURCE_DATA data{contents, 0, 0};
        need(device->CreateBuffer(&about, contents ? &data : nullptr, &into), "buffer");
    }
    void texture(UINT width, UINT height, DXGI_FORMAT format, UINT bind, const void* contents, ComPtr<ID3D11Texture2D>& into) {
        const D3D11_TEXTURE2D_DESC about{width, height, 1, 1, format, {1, 0}, D3D11_USAGE_DEFAULT, bind, 0, 0};
        const D3D11_SUBRESOURCE_DATA data{contents, width * 4, 0};
        need(device->CreateTexture2D(&about, contents ? &data : nullptr, &into), "texture");
    }
};

void Side::make(IDXGIAdapter1* adapter) {
    const D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
    need(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context), "directx11");
    need(device->CreateComputeShader(step::g_main, sizeof(step::g_main), nullptr, &step), "shader");
    need(device->CreateComputeShader(fog::g_main, sizeof(fog::g_main), nullptr, &fog), "shader");
    need(device->CreateComputeShader(picture::g_main, sizeof(picture::g_main), nullptr, &picture), "shader");
    need(device->CreateComputeShader(room::g_main, sizeof(room::g_main), nullptr, &room), "shader");
    need(device->CreateVertexShader(mesh::g_main, sizeof(mesh::g_main), nullptr, &mesh), "shader");
    need(device->CreateVertexShader(corners::g_main, sizeof(corners::g_main), nullptr, &corners), "shader");
    need(device->CreatePixelShader(layers::g_main, sizeof(layers::g_main), nullptr, &layers), "shader");
    need(device->CreatePixelShader(thing::g_main, sizeof(thing::g_main), nullptr, &thing), "shader");
    const D3D11_INPUT_ELEMENT_DESC parts[] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
                                              {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    need(device->CreateInputLayout(parts, 2, mesh::g_main, sizeof(mesh::g_main), &input), "layout");
    D3D11_SAMPLER_DESC smooth{};
    smooth.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    smooth.AddressU = smooth.AddressV = smooth.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    need(device->CreateSamplerState(&smooth, &reader), "sampler");

    // Textures without any order
    std::vector<UINT> texels(BIG * BIG);
    UINT random = 12345;
    for (UINT& texel : texels) texel = random = random * 1664525 + 1013904223;
    ComPtr<ID3D11Texture2D> made;
    texture(BIG, BIG, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, texels.data(), made);
    need(device->CreateShaderResourceView(made.Get(), nullptr, &big), "view");
    for (UINT i = 0; i < SETS; i++) {
        texture(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, texels.data() + i * 4096, made);
        need(device->CreateShaderResourceView(made.Get(), nullptr, &little[i]), "view");
    }

    std::vector<Corner> points;
    std::vector<UINT> order;
    for (UINT y = 0; y <= SIDE; y++) for (UINT x = 0; x <= SIDE; x++) {
        const float u = float(x) / SIDE, v = float(y) / SIDE;
        points.push_back({{u * 2 - 1, 1 - v * 2, 0.1f + 0.4f * u * v}, {u, v}});
    }
    for (UINT y = 0; y < SIDE; y++) for (UINT x = 0; x < SIDE; x++) {
        const UINT n = y * (SIDE + 1) + x;
        for (UINT i : {n, n + 1, n + SIDE + 1, n + SIDE + 1, n + 1, n + SIDE + 2}) order.push_back(i);
    }
    buffer(UINT(points.size() * sizeof(Corner)), D3D11_BIND_VERTEX_BUFFER, 0, 0, points.data(), vertices);
    buffer(UINT(order.size() * 4), D3D11_BIND_INDEX_BUFFER, 0, 0, order.data(), indices);
    buffer(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER, 0, 0, nullptr, constants);
    const std::vector<UINT> empty(FOUND);
    buffer(FOUND * 4, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, empty.data(), found);
    buffer(FOUND * 4, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, empty.data(), foundInFog);
    buffer(FOUND * 4, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, empty.data(), foundInPicture);
    need(device->CreateUnorderedAccessView(found.Get(), nullptr, &finds), "view");
    need(device->CreateUnorderedAccessView(foundInFog.Get(), nullptr, &findsInFog), "view");
    need(device->CreateUnorderedAccessView(foundInPicture.Get(), nullptr, &findsInPicture), "view");

    for (int i = 0; i < 4; i++) {
        texture(WIDTH, HEIGHT, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, targets[i]);
        need(device->CreateRenderTargetView(targets[i].Get(), nullptr, &drawn[i]), "view");
    }
    texture(WIDTH, HEIGHT, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, nullptr, depth);
    texture(SHADOW, SHADOW, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, nullptr, shadow);
    texture(512, 512, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, nullptr, tiles);
    need(device->CreateDepthStencilView(depth.Get(), nullptr, &depthView), "view");
    need(device->CreateDepthStencilView(shadow.Get(), nullptr, &shadowView), "view");
    need(device->CreateRenderTargetView(tiles.Get(), nullptr, &drawnTiles), "view");
    const std::vector<UINT64> nothing(128 * 128 * 64);
    const D3D11_SUBRESOURCE_DATA zeros{nothing.data(), 128 * 8, 128 * 128 * 8};
    for (int i = 0; i < 2; i++) {
        const D3D11_TEXTURE3D_DESC about{128, 128, 64, 1, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, 0, 0};
        need(device->CreateTexture3D(&about, &zeros, &rooms[i]), "room");
        need(device->CreateShaderResourceView(rooms[i].Get(), nullptr, &roomsOut[i]), "view");
        need(device->CreateUnorderedAccessView(rooms[i].Get(), nullptr, &roomsIn[i]), "view");
    }

    context->IASetInputLayout(input.Get());
    const UINT stride = sizeof(Corner), start = 0;
    context->IASetVertexBuffers(0, 1, vertices.GetAddressOf(), &stride, &start);
    context->IASetIndexBuffer(indices.Get(), DXGI_FORMAT_R32_UINT, 0);
    context->VSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->PSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->CSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->PSSetSamplers(0, 1, reader.GetAddressOf());
    context->CSSetSamplers(0, 1, reader.GetAddressOf());
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    need(device->CreateQuery(&query, &whole), "query");
    query.Query = D3D11_QUERY_TIMESTAMP;
    for (auto& time : times) need(device->CreateQuery(&query, &time), "query");
}

void Side::tell(UINT which) {
    Constants now{};
    for (int m = 0; m < 6; m++) for (int i = 0; i < 16; i++) now.turn[m][i] = (i % 5 ? 0.02f : 0.9f) + 0.001f * float((which * 7 + m * 3 + i) % 50);
    for (int m = 0; m < 8; m++) for (int i = 0; i < 4; i++) now.move[m][i] = 0.01f * float((which * 3 + m * 5 + i) % 40);
    now.which[0] = which;
    D3D11_MAPPED_SUBRESOURCE place;
    need(context->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &place), "constants");
    memcpy(place.pData, &now, sizeof(now));
    context->Unmap(constants.Get(), 0);
}

void Side::work(Part part) {
    if (part == TOGETHER) {
        work(SHADOWS);
        work(WHOLE);
        return;
    }
    ID3D11ShaderResourceView* const none[2]{};
    ID3D11UnorderedAccessView* const nowhere = nullptr;
    const auto see = [&](UINT width, UINT height) {
        const D3D11_VIEWPORT all{0, 0, float(width), float(height), 0, 1};
        context->RSSetViewports(1, &all);
    };
    if (part == PICTURES || part == SHADOWS) {
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(mesh.Get(), nullptr, 0);
        context->PSSetShader(part == PICTURES ? layers.Get() : nullptr, nullptr, 0);
        if (part == PICTURES) {
            ID3D11RenderTargetView* views[] = {drawn[0].Get(), drawn[1].Get(), drawn[2].Get(), drawn[3].Get()};
            for (auto* view : views) context->ClearRenderTargetView(view, std::vector<float>(4).data());
            context->ClearDepthStencilView(depthView.Get(), D3D11_CLEAR_DEPTH, 1, 0);
            context->OMSetRenderTargets(4, views, depthView.Get());
            context->PSSetShaderResources(0, 1, big.GetAddressOf());
            see(WIDTH, HEIGHT);
        } else {
            context->ClearDepthStencilView(shadowView.Get(), D3D11_CLEAR_DEPTH, 1, 0);
            context->OMSetRenderTargets(0, nullptr, shadowView.Get());
            see(SHADOW, SHADOW);
        }
        // From the back to the front, so that every one is drawn in full
        for (UINT i = COUNTS[part]; i--;) { tell(i); context->DrawIndexed(SIDE * SIDE * 6, 0, 0); }
        context->OMSetRenderTargets(0, nullptr, nullptr);
    } else if (part == TEXTURES) {
        context->CSSetShader(picture.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, big.GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, findsInPicture.GetAddressOf(), nullptr);
        for (UINT i = 0; i < COUNTS[part]; i++) context->Dispatch(64, 64, 1);
    } else if (part == ROOMS) {
        context->CSSetShader(room.Get(), nullptr, 0);
        for (UINT i = 0; i < COUNTS[part]; i++) {
            context->CSSetShaderResources(0, 1, none);
            context->CSSetUnorderedAccessViews(0, 1, roomsIn[i % 2].GetAddressOf(), nullptr);
            context->CSSetShaderResources(0, 1, roomsOut[(i + 1) % 2].GetAddressOf());
            context->Dispatch(32, 32, 16);
        }
    } else if (part == FOG) {
        context->CSSetShader(fog.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, little[1].GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, findsInFog.GetAddressOf(), nullptr);
        // Every fourth with an odd number of groups next to each other
        for (UINT i = 0; i < FOGS_IN; i++) { tell(i); context->Dispatch(i % 4 == 3 ? 9 : 10, 8, 2); }
    } else if (part == STEPS || part == WHOLE) {
        context->CSSetShader(step.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, little[0].GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, finds.GetAddressOf(), nullptr);
        // As much work in one step as in all of the small ones
        if (part == WHOLE) { tell(0); context->Dispatch(10, 8, 2 * STEPS_IN); }
        else for (UINT i = 0; i < STEPS_IN; i++) {
            tell(i);
            if (i % 8 == 7) context->CSSetShaderResources(0, 1, little[i / 8 % SETS].GetAddressOf());
            context->Dispatch(10, 8, 2);
        }
    } else {
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context->VSSetShader(corners.Get(), nullptr, 0);
        context->PSSetShader(thing.Get(), nullptr, 0);
        context->ClearRenderTargetView(drawnTiles.Get(), std::vector<float>(4).data());
        context->OMSetRenderTargets(1, drawnTiles.GetAddressOf(), nullptr);
        see(512, 512);
        for (UINT i = 0; i < DRAWS_IN; i++) {
            // Often only the constants are new, sometimes one texture or both, and now and then nothing is drawn.
            if (i % 4 == 0) context->PSSetShaderResources(0, 1, little[i / 4 % SETS].GetAddressOf());
            if (i % 12 == 0) context->PSSetShaderResources(1, 1, little[i / 12 % SETS].GetAddressOf());
            tell(i);
            if (i % 50 == 49) context->DrawInstanced(4, 0, 0, 0);
            else context->Draw(4, 0);
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
    }
    context->CSSetShaderResources(0, 1, none);
    context->CSSetUnorderedAccessViews(0, 1, &nowhere, nullptr);
}

std::vector<BYTE> Side::read(ID3D11Resource* from) {
    ComPtr<ID3D11Resource> copy;
    D3D11_RESOURCE_DIMENSION kind;
    from->GetType(&kind);
    UINT rows = 1, slices = 1, bytes = 0;
    if (kind == D3D11_RESOURCE_DIMENSION_BUFFER) {
        const D3D11_BUFFER_DESC about{bytes = FOUND * 4, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
        ComPtr<ID3D11Buffer> made;
        need(device->CreateBuffer(&about, nullptr, &made), "copy");
        copy = made;
    } else if (kind == D3D11_RESOURCE_DIMENSION_TEXTURE2D) {
        D3D11_TEXTURE2D_DESC about;
        static_cast<ID3D11Texture2D*>(from)->GetDesc(&about);
        rows = about.Height;
        bytes = about.Width * (about.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4);
        about.Usage = D3D11_USAGE_STAGING, about.BindFlags = 0, about.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> made;
        need(device->CreateTexture2D(&about, nullptr, &made), "copy");
        copy = made;
    } else {
        D3D11_TEXTURE3D_DESC about;
        static_cast<ID3D11Texture3D*>(from)->GetDesc(&about);
        rows = about.Height, slices = about.Depth, bytes = about.Width * 8;
        about.Usage = D3D11_USAGE_STAGING, about.BindFlags = 0, about.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture3D> made;
        need(device->CreateTexture3D(&about, nullptr, &made), "copy");
        copy = made;
    }
    context->CopyResource(copy.Get(), from);
    D3D11_MAPPED_SUBRESOURCE place;
    need(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &place), "result");
    std::vector<BYTE> all;
    for (UINT z = 0; z < slices; z++) for (UINT y = 0; y < rows; y++) {
        const BYTE* row = static_cast<BYTE*>(place.pData) + z * place.DepthPitch + y * place.RowPitch;
        all.insert(all.end(), row, row + bytes);
    }
    context->Unmap(copy.Get(), 0);
    return all;
}

double middle(std::vector<double> all) {
    std::sort(all.begin(), all.end());
    return all[all.size() / 2];
}

}  // namespace

int testPace(IDXGIAdapter1* adapter) {
    // The driver counts devices, so the first is the new way and the second the old one.
    const std::unique_ptr<Side> sides[] = {std::make_unique<Side>(), std::make_unique<Side>()};
    for (auto& side : sides) side->make(adapter);
    // Shaders are finished in the background, and a slower one is used until then.
    for (int again = 0; again < 2; again++) {
        for (auto& side : sides) {
            for (int part = 0; part < PARTS; part++) side->work(Part(part));
            side->context->Flush();
        }
        Sleep(again ? 200 : 1500);
    }

    LARGE_INTEGER second, before, after;
    QueryPerformanceFrequency(&second);
    std::vector<double> processor[2][PARTS];
    for (auto& side : sides) side->context->Begin(side->whole.Get());
    for (UINT round = 0; round < ROUNDS; round++) for (int part = 0; part < PARTS; part++) for (int turn = 0; turn < 2; turn++) {
        // Who comes first changes, so that neither always works on a chip the other one woke up.
        Side& side = *sides[(turn + round) % 2];
        ID3D11Query* const* times = side.times[(round * PARTS + part) * 2].GetAddressOf();
        side.context->End(times[0]);
        QueryPerformanceCounter(&before);
        side.work(Part(part));
        QueryPerformanceCounter(&after);
        side.context->End(side.times[(round * PARTS + part) * 2 + 1].Get());
        side.context->Flush();
        // One at a time: work of the other device in between would count as this one's.
        UINT64 at;
        while (side.context->GetData(side.times[(round * PARTS + part) * 2 + 1].Get(), &at, sizeof(at), 0) == S_FALSE) Sleep(0);
        processor[(turn + round) % 2][part].push_back(double(after.QuadPart - before.QuadPart) * 1e6 / double(second.QuadPart) / COUNTS[part]);
    }
    std::vector<double> taken[2][PARTS];
    for (int i = 0; i < 2; i++) {
        Side& side = *sides[i];
        side.context->End(side.whole.Get());
        side.context->Flush();
        HRESULT result;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        while ((result = side.context->GetData(side.whole.Get(), &clock, sizeof(clock), 0)) == S_FALSE) Sleep(1);
        need(result, "time");
        for (UINT round = 0; round < ROUNDS; round++) for (int part = 0; part < PARTS; part++) {
            UINT64 at[2];
            for (int n = 0; n < 2; n++) {
                while ((result = side.context->GetData(side.times[(round * PARTS + part) * 2 + n].Get(), &at[n], sizeof(at[n]), 0)) == S_FALSE) Sleep(1);
                need(result, "time");
            }
            taken[i][part].push_back(double(at[1] - at[0]) * 1e6 / double(clock.Frequency) / COUNTS[part]);
        }
    }
    printf("pace, millionths of a second:");
    for (int part = 0; part < PARTS; part++) printf(" %s %.2f %.2f", NAMES[part], middle(taken[0][part]), middle(taken[1][part]));
    printf("\npace, processor:");
    for (int part = 0; part < PARTS; part++) printf(" %s %.2f %.2f", NAMES[part], middle(processor[0][part]), middle(processor[1][part]));
    // Each round for itself, because the clock is the same only within one.
    printf("\npace, new to old:");
    double all = 0;
    for (int part = 0; part < PARTS; part++) {
        std::vector<double> ratios;
        for (UINT round = 0; round < ROUNDS; round++) if (taken[1][part][round] > 0) ratios.push_back(taken[0][part][round] / taken[1][part][round]);
        const double ratio = ratios.empty() ? 1 : middle(ratios);
        printf(" %s %.3f", NAMES[part], ratio);
        all += ratio / PARTS;
    }
    printf(" all %.3f\n", all);
    // How much of the time of both the two take when nothing keeps them apart. 1 is one after the other.
    printf("pace, side by side:");
    for (int i = 0; i < 2; i++) {
        std::vector<double> parts;
        for (UINT round = 0; round < ROUNDS; round++)
            parts.push_back(taken[i][TOGETHER][round] / std::max(0.001, taken[i][SHADOWS][round] * COUNTS[SHADOWS] + taken[i][WHOLE][round]));
        printf(" %.2f", middle(parts));
    }
    puts("");

    int failures = 0;
    const auto compare = [&](const char* name, ID3D11Resource* one, ID3D11Resource* two) {
        const std::vector<BYTE> a = sides[0]->read(one), b = sides[1]->read(two);
        size_t different = 0, filled = 0;
        for (size_t i = 0; i < a.size(); i++) different += a[i] != b[i], filled += a[i] != 0;
        const bool good = a.size() == b.size() && !different && filled > a.size() / 8;
        if (!good) printf("%s: %zu of %zu bytes differ, %zu filled\n", name, different, a.size(), filled);
        failures += !good;
    };
    for (int i = 0; i < 4; i++) compare("pictures", sides[0]->targets[i].Get(), sides[1]->targets[i].Get());
    compare("shadows", sides[0]->shadow.Get(), sides[1]->shadow.Get());
    compare("textures", sides[0]->foundInPicture.Get(), sides[1]->foundInPicture.Get());
    compare("rooms", sides[0]->rooms[0].Get(), sides[1]->rooms[0].Get());
    compare("steps", sides[0]->found.Get(), sides[1]->found.Get());
    compare("fog", sides[0]->foundInFog.Get(), sides[1]->foundInFog.Get());
    compare("draws", sides[0]->tiles.Get(), sides[1]->tiles.Get());
    printf("pace, same result=%s\n", failures ? "failed" : "ok");
    return failures;
}
