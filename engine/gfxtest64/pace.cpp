// Part of gfxtest64.exe: "gfxtest64.exe pace". The app's own graphics driver does some things in another way than Mesa's
// (engine/turnip.py), and which one is faster only a phone can tell. With PLAYCREST_TRY the driver gives every second device
// of a program the old way. So this makes two, lets them do the same work in turns, and compares the chip's time. Because they
// take turns, it does not matter that the chip's clock changes with the heat. Both have to draw exactly the same. Then it
// makes two more, of which the first has the old way: two devices are never quite as fast as each other, and only what is
// faster both times is faster because of its way. "gfxtest64.exe pace alone" is for drivers that cannot be in one program: see
// testAlone.
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <memory>
#include <stdio.h>
#include <string>
#include <string.h>
#include <vector>
#include <wrl/client.h>

namespace step {
#include "pace_step.h"
}
namespace gather {
#include "pace_gather.h"
}
namespace mark {
#include "pace_mark.h"
}
namespace prepare {
#include "pace_prepare.h"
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
namespace fill {
#include "pace_fill.h"
}
namespace nearby {
#include "pace_near.h"
}
namespace scattered {
#include "pace_far.h"
}

using Microsoft::WRL::ComPtr;

namespace {

// ATLAS, NEAR_BY and SCATTERED are about 256 MB of memory, as a large game's shadows and textures are.
// STEPS writes 128 times into the same buffer, so DirectX lets each wait for the one before. The next ones show what that costs
// and what can be saved: WHOLE is the same work in one step. FREE is STEPS without the waits. SAME is FREE with nothing told to
// the chip in between. GATHER is what a driver could make of FREE: one step in which every group finds its own constants.
// HIDDEN draws the depth first and then much that lies behind it, after a small draw whose pixels write into a buffer. Then
// depth goes the other way, and such a draw is the first to write it. A last pass finds what was left there.
// PLAIN and TOLD are 1024 draws of two triangles, with nothing told in between and with new constants for each.
// A phone draws all this for half a minute before its first game, so only what a way can change is timed: see timed().
enum Part { PICTURES, SHADOWS, ATLAS, TEXTURES, ROOMS, STEPS, WHOLE, FREE, SAME, GATHER, PLAIN, TOLD, HIDDEN, NEAR_BY, SCATTERED, PARTS };
const char* const NAMES[] = {"pictures", "shadows", "atlas", "textures", "rooms", "steps", "whole", "free", "same", "gather", "plain", "told", "hidden", "near", "scattered"};
// How often the work of a part is done, for the time of one of them.
constexpr UINT STEPS_IN = 128, DRAWS = 1024, COUNTS[] = {12, 100, 32, 4, 4, STEPS_IN, 1, STEPS_IN, STEPS_IN, STEPS_IN, DRAWS, DRAWS, 24, 1, 1};
constexpr UINT ROUNDS = 10, WIDTH = 1066, HEIGHT = 600, SHADOW = 512, BIG = 2048, SIDE = 64, FOUND = STEPS_IN * 10240, SETS = 4;
constexpr UINT ATLAS_WIDTH = 8192, ATLAS_HEIGHT = 4096, VALUES = 32 << 20;

// [ways] are the letters of engine/turnip.py that this run is about, or null for everything. Reading memory all over takes most
// of the time by far and says something only about pages.
bool timed(int part, const char* ways) {
    if (!ways) return true;
    const bool memory = part == ATLAS || part == NEAR_BY || part == SCATTERED;
    return strchr(ways, 'p') ? memory || part <= ROOMS : !memory;
}

struct Constants { float turn[6][16], move[8][4]; UINT which[4]; };
struct Corner { float at[3], where[2]; };

// Of DXVK: lets steps that write into the same buffer or picture run side by side. Games ask for it through NVIDIA's or AMD's
// libraries, and DXVK itself does for some games. Only the last one is used here, the others keep its place.
MIDL_INTERFACE("fd0bca13-5cb6-4c3a-987e-4750de2ca791") Overlap : public IUnknown {
    virtual void STDMETHODCALLTYPE unused1(UINT, ID3D11Buffer*, UINT, UINT) = 0;
    virtual void STDMETHODCALLTYPE unused2(UINT, ID3D11Buffer*, UINT, UINT) = 0;
    virtual void STDMETHODCALLTYPE unused3(UINT, ID3D11Buffer*, UINT, ID3D11Buffer*, UINT, UINT) = 0;
    virtual void STDMETHODCALLTYPE unused4(UINT, ID3D11Buffer*, UINT, ID3D11Buffer*, UINT, UINT) = 0;
    virtual void STDMETHODCALLTYPE unused5(BOOL, FLOAT, FLOAT) = 0;
    virtual void STDMETHODCALLTYPE allow(UINT writesAfterWrites) = 0;
};

void need(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    printf("%s=failed %08lx\nresult=failed\n", what, result);
    fflush(stdout);
    ExitProcess(1);
}

// What a step or draw is told.
Constants about(UINT which) {
    Constants now{};
    for (int m = 0; m < 6; m++) for (int i = 0; i < 16; i++) now.turn[m][i] = (i % 5 ? 0.02f : 0.9f) + 0.001f * float((which * 7 + m * 3 + i) % 50);
    for (int m = 0; m < 8; m++) for (int i = 0; i < 4; i++) now.move[m][i] = 0.01f * float((which * 3 + m * 5 + i) % 40);
    now.which[0] = which;
    return now;
}

// Everything on one device, the same for both.
struct Side {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11ComputeShader> step, gather, prepare, picture, room, fill, nearby, scattered;
    ComPtr<ID3D11VertexShader> mesh;
    ComPtr<ID3D11PixelShader> layers, mark;
    ComPtr<ID3D11DepthStencilState> asItIs, reversed, reversedAsItIs;
    ComPtr<ID3D11InputLayout> input;
    ComPtr<ID3D11SamplerState> reader;
    ComPtr<ID3D11Buffer> constants, everyones, ready, vertices, indices, values, found[PARTS];
    ComPtr<ID3D11UnorderedAccessView> finds[PARTS], valuesIn, readyIn, roomsIn[2];
    ComPtr<Overlap> overlap;
    ComPtr<ID3D11Texture2D> targets[4], depth, shadow, tiny, atlas, seen;
    ComPtr<ID3D11Texture3D> rooms[2];
    ComPtr<ID3D11RenderTargetView> drawn[4], seenView;
    ComPtr<ID3D11DepthStencilView> depthView, shadowView, tinyView, atlasView;
    ComPtr<ID3D11ShaderResourceView> big, little[SETS], roomsOut[2], atlasOut, valuesOut, everyonesOut, readyOut;
    ComPtr<ID3D11Query> whole, times[ROUNDS * PARTS * 2];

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
    need(device->CreateComputeShader(gather::g_main, sizeof(gather::g_main), nullptr, &gather), "shader");
    need(device->CreateComputeShader(prepare::g_main, sizeof(prepare::g_main), nullptr, &prepare), "shader");
    context.As(&overlap);  // not there with Windows' own DirectX
    need(device->CreateComputeShader(fill::g_main, sizeof(fill::g_main), nullptr, &fill), "shader");
    need(device->CreateComputeShader(nearby::g_main, sizeof(nearby::g_main), nullptr, &nearby), "shader");
    need(device->CreateComputeShader(scattered::g_main, sizeof(scattered::g_main), nullptr, &scattered), "shader");
    need(device->CreateComputeShader(picture::g_main, sizeof(picture::g_main), nullptr, &picture), "shader");
    need(device->CreateComputeShader(room::g_main, sizeof(room::g_main), nullptr, &room), "shader");
    need(device->CreateVertexShader(mesh::g_main, sizeof(mesh::g_main), nullptr, &mesh), "shader");
    need(device->CreatePixelShader(layers::g_main, sizeof(layers::g_main), nullptr, &layers), "shader");
    need(device->CreatePixelShader(mark::g_main, sizeof(mark::g_main), nullptr, &mark), "shader");
    D3D11_DEPTH_STENCIL_DESC compares{};
    compares.DepthEnable = TRUE;
    compares.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    need(device->CreateDepthStencilState(&compares, &asItIs), "state");
    compares.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    need(device->CreateDepthStencilState(&compares, &reversedAsItIs), "state");
    compares.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    need(device->CreateDepthStencilState(&compares, &reversed), "state");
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
    for (int part : {TEXTURES, STEPS, WHOLE, FREE, SAME, GATHER, HIDDEN, NEAR_BY, SCATTERED}) {
        buffer(FOUND * 4, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, empty.data(), found[part]);
        need(device->CreateUnorderedAccessView(found[part].Get(), nullptr, &finds[part]), "view");
    }
    std::vector<Constants> all;
    for (UINT i = 0; i < STEPS_IN; i++) all.push_back(about(i));
    buffer(UINT(all.size() * sizeof(Constants)), D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Constants), all.data(), everyones);
    need(device->CreateShaderResourceView(everyones.Get(), nullptr, &everyonesOut), "view");
    buffer(STEPS_IN * 16, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, nullptr, ready);
    need(device->CreateUnorderedAccessView(ready.Get(), nullptr, &readyIn), "view");
    need(device->CreateShaderResourceView(ready.Get(), nullptr, &readyOut), "view");
    buffer(VALUES * 4, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, nullptr, values);
    need(device->CreateUnorderedAccessView(values.Get(), nullptr, &valuesIn), "view");
    need(device->CreateShaderResourceView(values.Get(), nullptr, &valuesOut), "view");
    context->CSSetShader(fill.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(0, 1, valuesIn.GetAddressOf(), nullptr);
    context->Dispatch(512, VALUES / 32768, 1);

    for (int i = 0; i < 4; i++) {
        texture(WIDTH, HEIGHT, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, targets[i]);
        need(device->CreateRenderTargetView(targets[i].Get(), nullptr, &drawn[i]), "view");
    }
    texture(WIDTH, HEIGHT, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET, nullptr, seen);
    need(device->CreateRenderTargetView(seen.Get(), nullptr, &seenView), "view");
    texture(WIDTH, HEIGHT, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, nullptr, depth);
    texture(SHADOW, SHADOW, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, nullptr, shadow);
    texture(SHADOW, SHADOW, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, nullptr, tiny);
    need(device->CreateDepthStencilView(tiny.Get(), nullptr, &tinyView), "view");
    texture(ATLAS_WIDTH, ATLAS_HEIGHT, DXGI_FORMAT_R32_TYPELESS, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, nullptr, atlas);
    const D3D11_DEPTH_STENCIL_VIEW_DESC asDepth{DXGI_FORMAT_D32_FLOAT, D3D11_DSV_DIMENSION_TEXTURE2D, 0, {}};
    D3D11_SHADER_RESOURCE_VIEW_DESC asTexels{DXGI_FORMAT_R32_FLOAT, D3D11_SRV_DIMENSION_TEXTURE2D, {}};
    asTexels.Texture2D.MipLevels = 1;
    need(device->CreateDepthStencilView(atlas.Get(), &asDepth, &atlasView), "view");
    need(device->CreateShaderResourceView(atlas.Get(), &asTexels, &atlasOut), "view");
    need(device->CreateDepthStencilView(depth.Get(), nullptr, &depthView), "view");
    need(device->CreateDepthStencilView(shadow.Get(), nullptr, &shadowView), "view");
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
    const Constants now = about(which);
    D3D11_MAPPED_SUBRESOURCE place;
    need(context->Map(constants.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &place), "constants");
    memcpy(place.pData, &now, sizeof(now));
    context->Unmap(constants.Get(), 0);
}

void Side::work(Part part) {
    ID3D11ShaderResourceView* const none[2]{};
    ID3D11UnorderedAccessView* const nowhere = nullptr;
    const auto see = [&](UINT width, UINT height, UINT left = 0, UINT top = 0) {
        const D3D11_VIEWPORT all{float(left), float(top), float(width), float(height), 0, 1};
        context->RSSetViewports(1, &all);
    };
    if (part == PICTURES || part == SHADOWS || part == ATLAS) {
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
            ID3D11DepthStencilView* const into = (part == ATLAS ? atlasView : shadowView).Get();
            context->ClearDepthStencilView(into, D3D11_CLEAR_DEPTH, 1, 0);
            context->OMSetRenderTargets(0, nullptr, into);
            see(SHADOW, SHADOW);
        }
        // From the back to the front, so that every one is drawn in full
        for (UINT i = COUNTS[part]; i--;) {
            if (part == ATLAS) see(ATLAS_WIDTH / 8, ATLAS_HEIGHT / 4, i % 8 * ATLAS_WIDTH / 8, i / 8 * ATLAS_HEIGHT / 4);
            tell(i);
            context->DrawIndexed(SIDE * SIDE * 6, 0, 0);
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
    } else if (part == PLAIN || part == TOLD) {
        // Depth alone, as in shadows. Each draw is another square of the mesh, 8 pixels wide.
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(mesh.Get(), nullptr, 0);
        context->PSSetShader(nullptr, nullptr, 0);
        context->ClearDepthStencilView(tinyView.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        context->OMSetRenderTargets(0, nullptr, tinyView.Get());
        see(SHADOW, SHADOW);
        tell(0);
        for (UINT i = 0; i < DRAWS; i++) {
            if (part == TOLD && i) tell(i % 64);
            context->DrawIndexed(6, i * 24, 0);
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
    } else if (part == HIDDEN) {
        const auto from = [&](float near_, float far_) {
            const D3D11_VIEWPORT area{0, 0, float(WIDTH), float(HEIGHT), near_, far_};
            context->RSSetViewports(1, &area);
        };
        const float black[4]{};
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(mesh.Get(), nullptr, 0);
        context->PSSetShader(nullptr, nullptr, 0);
        context->ClearDepthStencilView(depthView.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        context->ClearRenderTargetView(seenView.Get(), black);
        context->OMSetRenderTargets(0, nullptr, depthView.Get());
        from(0, 0.4f);
        tell(0);
        context->DrawIndexed(SIDE * SIDE * 6, 0, 0);
        context->OMSetDepthStencilState(asItIs.Get(), 0);
        context->OMSetRenderTargetsAndUnorderedAccessViews(1, seenView.GetAddressOf(), depthView.Get(), 4, 1, finds[part].GetAddressOf(), nullptr);
        context->PSSetShader(mark.Get(), nullptr, 0);
        context->DrawIndexed(6, 0, 0);
        context->PSSetShader(layers.Get(), nullptr, 0);
        context->PSSetShaderResources(0, 1, big.GetAddressOf());
        context->PSSetSamplers(0, 1, reader.GetAddressOf());
        from(0.6f, 1);
        for (UINT i = 0; i < COUNTS[part]; i++) context->DrawIndexed(SIDE * SIDE * 6, 0, 0);
        from(0, 0.4f);
        context->DrawIndexed(SIDE * SIDE * 6, 0, 0);
        // The other way round: near is 1, and what writes into the buffer is also the first to write depth.
        context->ClearDepthStencilView(depthView.Get(), D3D11_CLEAR_DEPTH, 0, 0);
        context->OMSetDepthStencilState(reversed.Get(), 0);
        context->PSSetShader(mark.Get(), nullptr, 0);
        from(0.7f, 1);
        context->DrawIndexed(SIDE * SIDE * 3, 0, 0);
        context->PSSetShader(layers.Get(), nullptr, 0);
        from(0.2f, 0.6f);
        context->DrawIndexed(SIDE * SIDE * 6, 0, 0);
        // After another picture's depth, a new pass goes on with this one, asks it both ways and writes none.
        context->OMSetRenderTargets(0, nullptr, tinyView.Get());
        context->ClearDepthStencilView(tinyView.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        context->OMSetDepthStencilState(nullptr, 0);
        context->PSSetShader(nullptr, nullptr, 0);
        context->DrawIndexed(6, 0, 0);
        context->PSSetShader(layers.Get(), nullptr, 0);
        context->OMSetRenderTargets(1, seenView.GetAddressOf(), depthView.Get());
        context->OMSetDepthStencilState(asItIs.Get(), 0);
        from(0.3f, 0.65f);
        context->DrawIndexed(SIDE * SIDE * 3, 0, 0);
        context->OMSetDepthStencilState(reversedAsItIs.Get(), 0);
        from(0.65f, 0.8f);
        context->DrawIndexed(SIDE * SIDE * 6, 0, 0);
        context->OMSetDepthStencilState(nullptr, 0);
        context->OMSetRenderTargets(0, nullptr, nullptr);
    } else if (part == TEXTURES) {
        context->CSSetShader(picture.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, big.GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, finds[part].GetAddressOf(), nullptr);
        for (UINT i = 0; i < COUNTS[part]; i++) context->Dispatch(64, 64, 1);
    } else if (part == ROOMS) {
        context->CSSetShader(room.Get(), nullptr, 0);
        for (UINT i = 0; i < COUNTS[part]; i++) {
            context->CSSetShaderResources(0, 1, none);
            context->CSSetUnorderedAccessViews(0, 1, roomsIn[i % 2].GetAddressOf(), nullptr);
            context->CSSetShaderResources(0, 1, roomsOut[(i + 1) % 2].GetAddressOf());
            context->Dispatch(32, 32, 16);
        }
    } else if (part == GATHER) {
        context->CSSetShader(prepare.Get(), nullptr, 0);
        context->CSSetShaderResources(1, 1, everyonesOut.GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, readyIn.GetAddressOf(), nullptr);
        context->Dispatch(STEPS_IN / 64, 1, 1);
        context->CSSetShader(gather.Get(), nullptr, 0);
        context->CSSetUnorderedAccessViews(0, 1, finds[part].GetAddressOf(), nullptr);
        ID3D11ShaderResourceView* const from[] = {little[0].Get(), readyOut.Get()};
        context->CSSetShaderResources(0, 2, from);
        context->Dispatch(10, 8, 2 * STEPS_IN);
    } else if (part == SAME) {
        context->CSSetShader(step.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, little[0].GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, finds[part].GetAddressOf(), nullptr);
        tell(0);
        if (overlap) overlap->allow(1);
        for (UINT i = 0; i < STEPS_IN; i++) context->Dispatch(10, 8, 2);
        if (overlap) overlap->allow(0);
    } else if (part == STEPS || part == WHOLE || part == FREE) {
        context->CSSetShader(step.Get(), nullptr, 0);
        context->CSSetShaderResources(0, 1, little[0].GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 1, finds[part].GetAddressOf(), nullptr);
        // As much work in one step as in all of the small ones
        if (part == FREE && overlap) overlap->allow(1);
        if (part == WHOLE) { tell(0); context->Dispatch(10, 8, 2 * STEPS_IN); }
        else for (UINT i = 0; i < STEPS_IN; i++) {
            tell(i);
            if (i % 8 == 7) context->CSSetShaderResources(0, 1, little[i / 8 % SETS].GetAddressOf());
            context->Dispatch(10, 8, 2);
        }
        if (part == FREE && overlap) overlap->allow(0);
    } else {
        ID3D11ShaderResourceView* const from[] = {atlasOut.Get(), valuesOut.Get()};
        context->CSSetShader((part == NEAR_BY ? nearby : scattered).Get(), nullptr, 0);
        context->CSSetShaderResources(0, 2, from);
        context->CSSetUnorderedAccessViews(0, 1, finds[part].GetAddressOf(), nullptr);
        context->Dispatch(64, 64, 1);
    }
    context->CSSetShaderResources(0, 2, none);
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

struct Pair {
    std::vector<double> taken[2][PARTS], processor[2][PARTS];
    int failures = 0;

    void measure(IDXGIAdapter1* adapter, const char* ways);
};

void Pair::measure(IDXGIAdapter1* adapter, const char* ways) {
    const std::unique_ptr<Side> sides[] = {std::make_unique<Side>(), std::make_unique<Side>()};
    for (auto& side : sides) side->make(adapter);
    // Shaders are finished in the background, and a slower one is used until then.
    for (int again = 0; again < 2; again++) {
        for (auto& side : sides) {
            for (int part = 0; part < PARTS; part++) side->work(Part(part));
            side->context->Flush();
        }
        Sleep(again ? 200 : 1000);
    }

    LARGE_INTEGER second, before, after;
    QueryPerformanceFrequency(&second);
    for (auto& side : sides) side->context->Begin(side->whole.Get());
    for (UINT round = 0; round < ROUNDS; round++) for (int part = 0; part < PARTS; part++) for (int turn = 0; turn < 2 && timed(part, ways); turn++) {
        // Who comes first changes, so that neither always works on a chip the other one woke up.
        Side& side = *sides[(turn + round) % 2];
        side.context->End(side.times[(round * PARTS + part) * 2].Get());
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
    for (int i = 0; i < 2; i++) {
        Side& side = *sides[i];
        side.context->End(side.whole.Get());
        side.context->Flush();
        HRESULT result;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        while ((result = side.context->GetData(side.whole.Get(), &clock, sizeof(clock), 0)) == S_FALSE) Sleep(1);
        need(result, "time");
        for (UINT round = 0; round < ROUNDS; round++) for (int part = 0; part < PARTS; part++) {
            if (!timed(part, ways)) continue;
            UINT64 at[2];
            for (int n = 0; n < 2; n++) {
                while ((result = side.context->GetData(side.times[(round * PARTS + part) * 2 + n].Get(), &at[n], sizeof(at[n]), 0)) == S_FALSE) Sleep(1);
                need(result, "time");
            }
            taken[i][part].push_back(double(at[1] - at[0]) * 1e6 / double(clock.Frequency) / COUNTS[part]);
        }
    }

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
    compare("rooms", sides[0]->rooms[0].Get(), sides[1]->rooms[0].Get());
    // What is wrong in ATLAS shows in SCATTERED, which reads it all over.
    compare("hidden", sides[0]->seen.Get(), sides[1]->seen.Get());
    compare("told", sides[0]->tiny.Get(), sides[1]->tiny.Get());
    compare("unordered", sides[0]->found[FREE].Get(), sides[0]->found[STEPS].Get());
    for (int part : {TEXTURES, STEPS, WHOLE, FREE, GATHER, NEAR_BY, SCATTERED}) compare(NAMES[part], sides[0]->found[part].Get(), sides[1]->found[part].Get());
}

// In MHz, or 0 where nobody tells, as on a PC. Only Adreno chips do.
int clockNow() {
    int now = 0;
    if (FILE* file = fopen("Z:\\sys\\class\\kgsl\\kgsl-3d0\\clock_mhz", "r")) {
        if (fscanf(file, "%d", &now) != 1) now = 0;
        fclose(file);
    }
    return now;
}

}  // namespace

// The same work on one device, for a driver that is alone in its program. Another program does it with the other driver, and as
// the chip's clock is then not the same, it is written down too. Each line is written at once: a driver that stops in one part
// has still answered for those before it, and the last line names the part. [without] has the parts to leave out. Two drivers
// round in their own ways, so the results are not compared byte by byte: their average shows whether the same was drawn.
int testAlone(IDXGIAdapter1* adapter, const char* without) {
    const auto side = std::make_unique<Side>();
    side->make(adapter);
    const auto wanted = [&](int part) {
        const std::string all = std::string(",") + (without ? without : "") + ",";
        return all.find(std::string(",") + NAMES[part] + ",") == std::string::npos;
    };
    // The clock is read as long as the chip works, because it falls as soon as there is nothing more to do.
    int slowest = 0, fastest = 0;
    const auto look = [&] {
        const int now = clockNow();
        slowest = slowest ? std::min(slowest, now) : now;
        fastest = std::max(fastest, now);
    };
    const auto finish = [&](ID3D11Query* last) {
        UINT64 at = 0;
        HRESULT result;
        side->context->End(last);
        side->context->Flush();
        slowest = fastest = 0;
        while ((result = side->context->GetData(last, &at, sizeof(at), 0)) == S_FALSE) look();
        need(result, "time");
        if (!fastest) look();
        return at;
    };
    for (int part = 0; part < PARTS; part++) {
        if (!wanted(part)) continue;
        printf("alone, first %s\n", NAMES[part]);
        fflush(stdout);
        side->work(Part(part));
        finish(side->times[0].Get());
    }
    // Shaders are finished in the background, and a slower one is used until then.
    Sleep(1000);
    side->context->Begin(side->whole.Get());
    side->context->End(side->whole.Get());
    HRESULT result;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
    side->context->Flush();
    while ((result = side->context->GetData(side->whole.Get(), &clock, sizeof(clock), 0)) == S_FALSE) Sleep(1);
    need(result, "time");
    // On the phone the first three parts were once measured at the slowest of the chip's clocks. It only rises after a while of work.
    const Part heavy = wanted(TEXTURES) ? TEXTURES : wanted(ROOMS) ? ROOMS : WHOLE;
    for (const ULONGLONG until = GetTickCount64() + 1500; wanted(heavy) && GetTickCount64() < until;) {
        for (int i = 0; i < 2; i++) side->work(heavy);
        finish(side->times[0].Get());
    }
    for (int part = 0; part < PARTS; part++) {
        if (!wanted(part)) continue;
        // A whole line, because one without an end does not arrive when the driver stops here.
        printf("alone, now %s\n", NAMES[part]);
        fflush(stdout);
        std::string line;
        // The first one only wakes the chip up, and shows how often the work has to be done for a time and a clock that can be
        // trusted. Many small draws are left at once: the processor takes longer for them than the chip, which would then wait.
        int often = 1;
        for (int round = 0; round < 6; round++) {
            side->context->End(side->times[0].Get());
            for (int i = 0; i < often; i++) side->work(Part(part));
            const UINT64 end = finish(side->times[1].Get());
            UINT64 start = 0;
            need(side->context->GetData(side->times[0].Get(), &start, sizeof(start), 0), "time");
            const double took = double(end - start) * 1e6 / double(clock.Frequency);
            if (round) {
                char text[80];
                sprintf(text, slowest == fastest ? " %.2f@%d" : " %.2f@%d-%d", took / often / COUNTS[part], slowest, fastest);
                line += text;
            } else if (part != PLAIN && part != TOLD) {
                often = std::clamp(int(15000 / std::max(took, 1.0)) + 1, 1, 40);
            }
        }
        printf("alone, %s:%s", NAMES[part], line.c_str());
        ID3D11Resource* const drew = part == PICTURES ? side->targets[0].Get() : part == SHADOWS ? side->shadow.Get() : part == HIDDEN ? side->seen.Get()
            : part == TOLD || part == PLAIN ? side->tiny.Get() : part == ROOMS ? static_cast<ID3D11Resource*>(side->rooms[0].Get()) : side->found[part].Get();
        if (drew) {
            double sum = 0;
            const std::vector<BYTE> all = side->read(drew);
            for (BYTE one : all) sum += one;
            printf(" average %.3f", sum / double(all.size()));
        }
        printf("\n");
        fflush(stdout);
    }
    // Everything is measured. What a driver does while it is taken down must not cost the result, so nothing of that is done.
    printf("result=ok\n");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 0);
    return 0;
}

int testPace(IDXGIAdapter1* adapter, const char* ways) {
    // The driver counts devices: the first and the fourth have the new way, the second and the third the old one.
    Pair pairs[2];
    for (auto& pair : pairs) pair.measure(adapter, ways);
    printf("pace, millionths of a second:");
    for (int part = 0; part < PARTS; part++) if (timed(part, ways))
        printf(" %s %.2f %.2f", NAMES[part], (middle(pairs[0].taken[0][part]) + middle(pairs[1].taken[1][part])) / 2, (middle(pairs[0].taken[1][part]) + middle(pairs[1].taken[0][part])) / 2);
    printf("\npace, processor:");
    for (int part = 0; part < PARTS; part++) if (timed(part, ways))
        printf(" %s %.2f %.2f", NAMES[part], (middle(pairs[0].processor[0][part]) + middle(pairs[1].processor[1][part])) / 2, (middle(pairs[0].processor[1][part]) + middle(pairs[1].processor[0][part])) / 2);
    // Each round for itself, because the clock is the same only within one. Two numbers: of the first pair and of the second.
    printf("\npace, new to old:");
    for (int part = 0; part < PARTS; part++) {
        if (!timed(part, ways)) continue;
        printf(" %s", NAMES[part]);
        for (int i = 0; i < 2; i++) {
            const auto &made = pairs[i].taken[i][part], &old = pairs[i].taken[1 - i][part];
            std::vector<double> ratios;
            for (UINT round = 0; round < ROUNDS; round++) if (old[round] > 0) ratios.push_back(made[round] / old[round]);
            printf(" %.3f", ratios.empty() ? 1 : middle(ratios));
        }
    }
    const int failures = pairs[0].failures + pairs[1].failures;
    printf("\npace, same result=%s\n", failures ? "failed" : "ok");
    return failures;
}
