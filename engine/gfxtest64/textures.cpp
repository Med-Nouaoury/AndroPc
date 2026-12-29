// Part of gfxtest64.exe: "gfxtest64.exe textures". Large games hold more than ten thousand textures of 64 pixels and less, and
// the app's own graphics driver keeps those in a way that takes less memory (engine/turnip.py). This compares each of
// many such textures, for every way in which games fill them, with the same contents in an array, which is too
// large to be kept like that. It also reads them back and compares every byte with what was put in.
#define NOMINMAX
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <wrl/client.h>

namespace single {
#include "textures.h"
}
namespace layered {
#include "layers.h"
}
namespace cube {
#include "cube.h"
}
namespace speed {
#include "speed.h"
}

using Microsoft::WRL::ComPtr;

namespace {

struct Format { const char* name; DXGI_FORMAT format; UINT bytes, block; float margin; };

const Format FORMATS[] = {
    {"BC1", DXGI_FORMAT_BC1_UNORM, 8, 4, 0.008f},          {"BC1 sRGB", DXGI_FORMAT_BC1_UNORM_SRGB, 8, 4, 0.008f},
    {"BC2", DXGI_FORMAT_BC2_UNORM, 16, 4, 0.008f},         {"BC3", DXGI_FORMAT_BC3_UNORM, 16, 4, 0.008f},
    {"BC4", DXGI_FORMAT_BC4_UNORM, 8, 4, 0.008f},          {"BC5", DXGI_FORMAT_BC5_UNORM, 16, 4, 0.008f},
    {"BC7", DXGI_FORMAT_BC7_UNORM, 16, 4, 0.008f},         {"BC7 sRGB", DXGI_FORMAT_BC7_UNORM_SRGB, 16, 4, 0.008f},
    {"RGBA8", DXGI_FORMAT_R8G8B8A8_UNORM, 4, 1, 0.008f},   {"RGBA8 sRGB", DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, 4, 1, 0.008f},
    {"BGRA8", DXGI_FORMAT_B8G8R8A8_UNORM, 4, 1, 0.008f},   {"R8", DXGI_FORMAT_R8_UNORM, 1, 1, 0.008f},
    {"RG8", DXGI_FORMAT_R8G8_UNORM, 2, 1, 0.008f},         {"R16", DXGI_FORMAT_R16_UNORM, 2, 1, 0.008f},
    {"RGB10A2", DXGI_FORMAT_R10G10B10A2_UNORM, 4, 1, 0.008f}, {"RGBA16", DXGI_FORMAT_R16G16B16A16_UNORM, 8, 1, 0.008f},
};

struct Size { UINT width, height; };
const Size SIZES[] = {{4, 4}, {8, 8}, {16, 16}, {32, 32}, {64, 64}, {128, 128}, {64, 16}, {16, 128}, {100, 60}};

// The array has this many layers, and the textures are its first ones: filled at once, later, from the array, and from each other.
constexpr UINT LAYERS = 16, WAYS = 5, FACES = 6;

struct About { UINT width, height, levels, layers, first, slot; float margin, unused; };

ComPtr<ID3D11Device> device;
ComPtr<ID3D11DeviceContext> context;
int bad;

void need(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    printf("%s=failed %08lx\nresult=failed\n", what, result);
    fflush(stdout);
    ExitProcess(1);
}

struct Texture {
    const Format& format;
    Size size;
    UINT levels, layers;
    std::vector<std::vector<BYTE>> parts;  // each level of each layer

    UINT across(UINT level) const { return (std::max(size.width >> level, 1u) + format.block - 1) / format.block; }
    UINT down(UINT level) const { return (std::max(size.height >> level, 1u) + format.block - 1) / format.block; }

    Texture(const Format& format_, Size size_, UINT layers_, UINT& seed) : format(format_), size(size_), levels(1), layers(layers_) {
        for (UINT side = std::max(size.width, size.height); side > 1; side /= 2) levels++;
        for (UINT part = 0; part < levels * layers; part++) {
            std::vector<BYTE> bytes(size_t(across(part % levels)) * down(part % levels) * format.bytes);
            for (auto& byte : bytes) byte = BYTE((seed = seed * 1103515245u + 12345u) >> 16);
            // Of the first two of BC7's bytes at least one bit must be set, or it is not a block.
            if (format.bytes == 16) for (size_t at = 0; at < bytes.size(); at += 16) bytes[at] |= 64;
            parts.push_back(std::move(bytes));
        }
    }

    ComPtr<ID3D11Texture2D> make(UINT first, UINT count, bool filled, UINT flags = 0, bool readable = false) const {
        D3D11_TEXTURE2D_DESC about{size.width, size.height, levels, count, format.format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, flags};
        if (readable) about.Usage = D3D11_USAGE_STAGING, about.BindFlags = 0, about.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        std::vector<D3D11_SUBRESOURCE_DATA> data;
        for (UINT part = 0; part < levels * count; part++) {
            data.push_back({parts[first * levels + part].data(), across(part % levels) * format.bytes, 0});
        }
        ComPtr<ID3D11Texture2D> made;
        need(device->CreateTexture2D(&about, filled ? data.data() : nullptr, &made), "texture");
        return made;
    }
};

ComPtr<ID3D11ShaderResourceView> view(ID3D11Texture2D* texture, D3D11_SRV_DIMENSION as, UINT levels, UINT layers) {
    D3D11_TEXTURE2D_DESC desc;
    texture->GetDesc(&desc);
    D3D11_SHADER_RESOURCE_VIEW_DESC about{};
    about.Format = desc.Format;
    about.ViewDimension = as;
    if (as == D3D11_SRV_DIMENSION_TEXTURE2D) about.Texture2D = {0, levels};
    else if (as == D3D11_SRV_DIMENSION_TEXTURE2DARRAY) about.Texture2DArray = {0, levels, 0, layers};
    else if (as == D3D11_SRV_DIMENSION_TEXTURECUBE) about.TextureCube = {0, levels};
    else about.TextureCubeArray = {0, levels, 0, 1};
    ComPtr<ID3D11ShaderResourceView> made;
    need(device->CreateShaderResourceView(texture, &about, &made), "view");
    return made;
}

UINT64 taken(IDXGIAdapter1* adapter) {
    ComPtr<IDXGIAdapter3> newer;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&newer)))) newer->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
    return info.CurrentUsage;
}

// How long the chip needs to read small textures as the driver keeps them, compared with the usual way: 1.00 is as fast.
// The usual way is that of an array, of which only the first layer is read. Both take turns, because the chip's clock changes.
double timeOf(const Format& format, ID3D11UnorderedAccessView* target, UINT seed) {
    constexpr UINT COUNT = 32, ROUNDS = 15;
    ComPtr<ID3D11ComputeShader> shader;
    need(device->CreateComputeShader(speed::g_main, sizeof(speed::g_main), nullptr, &shader), "shader");
    ComPtr<ID3D11ShaderResourceView> views[2][COUNT];
    ID3D11ShaderResourceView* bound[2][COUNT];
    for (UINT i = 0; i < COUNT; i++) {
        Texture all(format, {64, 64}, LAYERS, seed);
        for (UINT way = 0; way < 2; way++) {
            const UINT layers = way ? LAYERS : 1;
            views[way][i] = view(all.make(0, layers, true).Get(), D3D11_SRV_DIMENSION_TEXTURE2DARRAY, all.levels, layers);
            bound[way][i] = views[way][i].Get();
        }
    }
    ComPtr<ID3D11Query> times[ROUNDS * 2 + 1], whole;
    D3D11_QUERY_DESC query{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    need(device->CreateQuery(&query, &whole), "query");
    query.Query = D3D11_QUERY_TIMESTAMP;
    for (auto& time : times) need(device->CreateQuery(&query, &time), "query");
    context->CSSetShader(shader.Get(), nullptr, 0);
    context->CSSetUnorderedAccessViews(0, 1, &target, nullptr);
    context->Begin(whole.Get());
    context->End(times[0].Get());
    for (UINT i = 0; i < ROUNDS * 2; i++) {
        context->CSSetShaderResources(0, COUNT, bound[i % 2]);
        for (int again = 0; again < 4; again++) context->Dispatch(128, 128, 1);
        context->End(times[i + 1].Get());
    }
    context->End(whole.Get());
    context->Flush();
    UINT64 at[ROUNDS * 2 + 1];
    for (UINT i = 0; i <= ROUNDS * 2; i++) {
        HRESULT result;
        while ((result = context->GetData(times[i].Get(), &at[i], sizeof(at[i]), 0)) == S_FALSE) Sleep(1);
        need(result, "time");
    }
    std::vector<double> compared;
    for (UINT i = 1; i < ROUNDS; i++) {
        const double tight = double(at[i * 2 + 1] - at[i * 2]), usual = double(at[i * 2 + 2] - at[i * 2 + 1]);
        compared.push_back(usual > 0 ? tight / usual : 0);
    }
    std::sort(compared.begin(), compared.end());
    return compared[compared.size() / 2];
}

}  // namespace

int testTextures(IDXGIAdapter1* adapter) {
    const D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
    need(D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context), "directx11");

    ComPtr<ID3D11ComputeShader> shaders[3];
    need(device->CreateComputeShader(single::g_main, sizeof(single::g_main), nullptr, &shaders[0]), "shader");
    need(device->CreateComputeShader(layered::g_main, sizeof(layered::g_main), nullptr, &shaders[1]), "shader");
    need(device->CreateComputeShader(cube::g_main, sizeof(cube::g_main), nullptr, &shaders[2]), "shader");
    constexpr UINT SLOTS = UINT(std::size(FORMATS) * std::size(SIZES)) * (WAYS + 2);
    ComPtr<ID3D11Buffer> found, copy, constants;
    ComPtr<ID3D11UnorderedAccessView> target;
    ComPtr<ID3D11SamplerState> reader;
    D3D11_BUFFER_DESC buffer{SLOTS * 8, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4};
    need(device->CreateBuffer(&buffer, nullptr, &found), "buffer");
    need(device->CreateUnorderedAccessView(found.Get(), nullptr, &target), "buffer view");
    buffer = {SLOTS * 8, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
    need(device->CreateBuffer(&buffer, nullptr, &copy), "buffer");
    buffer = {sizeof(About), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    need(device->CreateBuffer(&buffer, nullptr, &constants), "buffer");
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    need(device->CreateSamplerState(&sampler, &reader), "sampler");
    const UINT zero[4] = {};
    context->ClearUnorderedAccessViewUint(target.Get(), zero);
    context->CSSetSamplers(0, 1, reader.GetAddressOf());
    context->CSSetConstantBuffers(0, 1, constants.GetAddressOf());
    context->CSSetUnorderedAccessViews(0, 1, target.GetAddressOf(), nullptr);

    UINT seed = 7, slot = 0, bytesWrong = 0, textures = 0;
    std::vector<char> names(SLOTS * 48);
    struct Readable { ComPtr<ID3D11Texture2D> texture; UINT first, count; };

    for (const Format& format : FORMATS) for (Size size : SIZES) {
        Texture all(format, size, LAYERS, seed);
        auto array = all.make(0, LAYERS, true, size.width == size.height ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0);
        auto arrayView = view(array.Get(), D3D11_SRV_DIMENSION_TEXTURE2DARRAY, all.levels, LAYERS);
        std::vector<Readable> readables;

        auto compare = [&](ID3D11Texture2D* texture, int kind, UINT first, UINT layers, const char* how) {
            snprintf(&names[slot * 48], 48, "%s %ux%u %s", format.name, size.width, size.height, how);
            About about{size.width, size.height, all.levels, layers, first, slot++, format.margin, 0};
            context->UpdateSubresource(constants.Get(), 0, nullptr, &about, 0, 0);
            const D3D11_SRV_DIMENSION as[] = {D3D11_SRV_DIMENSION_TEXTURE2D, D3D11_SRV_DIMENSION_TEXTURE2DARRAY, D3D11_SRV_DIMENSION_TEXTURECUBE};
            auto one = view(texture, as[kind], all.levels, layers);
            auto many = kind == 2 ? view(array.Get(), D3D11_SRV_DIMENSION_TEXTURECUBEARRAY, all.levels, 6) : arrayView;
            ID3D11ShaderResourceView* views[] = {one.Get(), many.Get()};
            context->CSSetShader(shaders[kind].Get(), nullptr, 0);
            context->CSSetShaderResources(0, 2, views);
            context->Dispatch((size.width + 7) / 8, (size.height + 7) / 8, layers);
            views[0] = views[1] = nullptr;
            context->CSSetShaderResources(0, 2, views);
            Readable copied{all.make(first, layers, false, 0, true), first, layers};
            context->CopyResource(copied.texture.Get(), texture);
            readables.push_back(std::move(copied));
            textures++;
        };

        ComPtr<ID3D11Texture2D> ways[WAYS];
        ways[0] = all.make(0, 1, true);
        for (UINT way = 1; way < WAYS; way++) ways[way] = all.make(way, 1, false);
        for (UINT level = 0; level < all.levels; level++) {
            const UINT row = all.across(level) * format.bytes;
            context->UpdateSubresource(ways[1].Get(), level, nullptr, all.parts[all.levels + level].data(), row, 0);
            context->CopySubresourceRegion(ways[2].Get(), level, 0, 0, 0, array.Get(), 2 * all.levels + level, nullptr);
            // In two halves, as games that load a texture bit by bit do
            const UINT height = std::max(size.height >> level, 1u), half = all.down(level) / 2 * format.block;
            const auto& part = all.parts[4 * all.levels + level];
            for (bool lower : {true, false}) {
                D3D11_BOX box{0, lower ? half : 0, 0, std::max(size.width >> level, 1u), lower ? height : half, 1};
                if (format.block > 1) box.right = all.across(level) * format.block, box.bottom = lower ? all.down(level) * format.block : half;
                if (box.bottom > box.top) context->UpdateSubresource(ways[4].Get(), level, &box, part.data() + (lower ? size_t(half / format.block) * row : 0), row, 0);
            }
        }
        auto between = all.make(3, 1, true);
        context->CopyResource(ways[3].Get(), between.Get());
        const char* how[WAYS] = {"made at once", "filled later", "from an array", "from another", "in halves"};
        for (UINT way = 0; way < WAYS; way++) compare(ways[way].Get(), 0, way, 1, how[way]);
        auto faces = all.make(0, FACES, true, size.width == size.height ? D3D11_RESOURCE_MISC_TEXTURECUBE : 0);
        compare(faces.Get(), 1, 0, FACES, "six layers");
        if (size.width == size.height) compare(faces.Get(), 2, 0, FACES, "cube");

        for (const Readable& read : readables) for (UINT part = 0; part < all.levels * read.count; part++) {
            D3D11_MAPPED_SUBRESOURCE map;
            need(context->Map(read.texture.Get(), part, D3D11_MAP_READ, 0, &map), "read back");
            const UINT level = part % all.levels, row = all.across(level) * format.bytes;
            const auto& wantedBytes = all.parts[read.first * all.levels + part];
            for (UINT y = 0; y < all.down(level); y++) {
                if (memcmp(static_cast<const BYTE*>(map.pData) + size_t(y) * map.RowPitch, wantedBytes.data() + size_t(y) * row, row)) {
                    if (!bytesWrong++) printf("first wrong bytes: %s %ux%u, layer %u, level %u, row %u\n", format.name, size.width, size.height, read.first, level, y);
                    break;
                }
            }
            context->Unmap(read.texture.Get(), part);
        }
    }

    context->CopyResource(copy.Get(), found.Get());
    D3D11_MAPPED_SUBRESOURCE map;
    need(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &map), "read back");
    const UINT* wrong = static_cast<const UINT*>(map.pData);
    for (UINT i = 0; i < slot; i++) {
        if (!wrong[i * 2] && !wrong[i * 2 + 1]) continue;
        if (++bad <= 12) printf("different: %s, %u texels, %u between them\n", &names[i * 48], wrong[i * 2], wrong[i * 2 + 1]);
    }
    context->Unmap(copy.Get(), 0);

    // What it is for
    Texture usual(FORMATS[6], {64, 64}, 1, seed);
    std::vector<ComPtr<ID3D11Texture2D>> many;
    const UINT64 before = taken(adapter);
    for (int i = 0; i < 6000; i++) {
        many.push_back(usual.make(0, 1, true));
        if (i % 500 == 499) context->Flush();
    }
    const double each = double(taken(adapter) - before) / 1024 / many.size();
    const double times[] = {timeOf(FORMATS[0], target.Get(), seed), timeOf(FORMATS[6], target.Get(), seed)};
    printf("time to read small textures=%.2f (BC1 %.2f, BC7 %.2f)\n", (times[0] + times[1]) / 2, times[0], times[1]);
    printf("compared=%u different=%d wrongbytes=%u kilobytes for a texture of 64 pixels=%.1f\n", textures, bad, bytesWrong, each);
    return bad + int(bytesWrong) + (textures != slot);
}
