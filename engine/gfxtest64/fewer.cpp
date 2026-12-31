// Part of gfxtest64.exe: "gfxtest64.exe fewer". A phone has less memory than many DirectX 12 games want for their textures, so our
// layer can leave out the largest levels of a texture, see playcrest_levels_less() in native/vkd3d.patch. The game does not know of
// it: it still fills all levels, copies them and looks at them. This does all of that and compares every block of what is left with
// what belongs there. PLAYCREST_TEXTURES=512 is a limit for the size. "fewer many" makes hundreds of textures instead, and
// PLAYCREST_CEILING=100 has the layer find out by itself how much to leave out. "fewer grow" copies old textures into larger ones.
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <wrl/client.h>

namespace look {
#include "fewer.h"
}

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT64 MB = 1 << 20;
constexpr UINT VIEWS = 4096;

int bad;

bool check(const char* name, bool fine) {
    if (!fine) {
        printf("%s=failed\n", name);
        bad++;
    }
    return fine;
}

bool check(const char* name, HRESULT result) {
    if (FAILED(result)) {
        printf("%s=failed %08lx\n", name, result);
        bad++;
    }
    return SUCCEEDED(result);
}

UINT number(const char* name) {
    char text[16]{};
    return GetEnvironmentVariableA(name, text, sizeof(text)) ? UINT(strtoul(text, nullptr, 10)) : 0;
}

UINT mark(UINT seed, UINT level, UINT layer, UINT x, UINT y) {
    UINT word = seed * 0x9e3779b1u ^ level * 0x85ebca77u ^ layer * 0xc2b2ae3du ^ x * 0x27d4eb2fu ^ y * 0x165667b1u;
    word ^= word >> 15;
    word *= 0x2c1b3c6du;
    word ^= word >> 12;
    return word & 0xffffu;
}

enum class Place { OWN, SMALL_HEAP, LARGE_HEAP };

struct Shape {
    const char* name;
    DXGI_FORMAT format;
    UINT width, height;
    UINT16 layers, levels;
    Place place;
    bool mayBeSmaller;
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;

    UINT kind() const { return format == DXGI_FORMAT_R8G8B8A8_UNORM ? 2 : format == DXGI_FORMAT_BC5_UNORM ? 1 : 0; }
    UINT side() const { return kind() == 2 ? 1 : 4; }
    UINT bytes() const { return kind() == 2 ? 4 : format == DXGI_FORMAT_BC1_UNORM ? 8 : 16; }
    UINT longer() const { return std::max(width, height); }
    D3D12_RESOURCE_DESC about(UINT64 alignment = 0) const {
        return {D3D12_RESOURCE_DIMENSION_TEXTURE2D, alignment, width, height, layers, levels, format, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, flags};
    }
    // How many levels are left out by a limit alone.
    UINT less(UINT limit) const {
        UINT less = 0;
        while (limit && mayBeSmaller && (longer() >> less) > limit) less++;
        return std::min({less, levels - 1u, 3u});
    }
};

class Fewer {
public:
    void go(IDXGIAdapter1* adapter, const char* what) {
        limit = number("PLAYCREST_TEXTURES");
        ceiling = number("PLAYCREST_CEILING");
        saves = number("PLAYCREST_FEWER") == 1;
        adapter->QueryInterface(IID_PPV_ARGS(&card));
        if (!check("device", D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) return;
        D3D12_COMMAND_QUEUE_DESC direct{};
        D3D12_DESCRIPTOR_HEAP_DESC entries{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, VIEWS, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
        if (!check("queue", device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue))) ||
            !check("fence", device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))) ||
            !check("allocator", device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
            !check("list", device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
            !check("upload", buffer(ROOM, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, upload)) ||
            !check("write", upload->Map(0, nullptr, reinterpret_cast<void**>(&bytes))) ||
            !check("readable", buffer(ROOM, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE, readable)) ||
            !check("read", readable->Map(0, nullptr, reinterpret_cast<void**>(&seen))) ||
            !check("results", buffer(VIEWS * 16, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, found)) ||
            !check("list of views", device->CreateDescriptorHeap(&entries, IID_PPV_ARGS(&views)))) return;
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants = {0, 0, 5};
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable = {1, &range};
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        D3D12_ROOT_SIGNATURE_DESC layout{3, parameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> text, error;
        if (!check("root signature text", D3D12SerializeRootSignature(&layout, D3D_ROOT_SIGNATURE_VERSION_1, &text, &error)) ||
            !check("root signature", device->CreateRootSignature(0, text->GetBufferPointer(), text->GetBufferSize(), IID_PPV_ARGS(&root)))) return;
        D3D12_COMPUTE_PIPELINE_STATE_DESC computes{};
        computes.pRootSignature = root.Get();
        computes.CS = {look::g_main, sizeof(look::g_main)};
        if (!check("pipeline", device->CreateComputePipelineState(&computes, IID_PPV_ARGS(&comparing)))) return;
        if (!strcmp(what, "many")) many();
        else if (!strcmp(what, "grow")) grow();
        else shapes();
    }

private:
    static constexpr UINT64 ROOM = 32 * MB;
    ComPtr<IDXGIAdapter3> card;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12Resource> upload, readable, found;
    ComPtr<ID3D12DescriptorHeap> views;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> comparing;
    std::vector<ComPtr<ID3D12Heap>> heaps;
    BYTE *bytes = nullptr, *seen = nullptr;
    HANDLE event = nullptr;
    UINT64 last = 0;
    UINT limit = 0, ceiling = 0, step = 0;
    bool saves = false;

    double used() {
        DXGI_QUERY_VIDEO_MEMORY_INFO own{}, rest{};
        if (!card || FAILED(card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &own))) return 0;
        const bool two = SUCCEEDED(card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &rest)) &&
                         (rest.AvailableForReservation != own.AvailableForReservation || rest.CurrentUsage != own.CurrentUsage);
        return double(own.CurrentUsage + (two ? rest.CurrentUsage : 0)) / MB;
    }

    HRESULT buffer(UINT64 size, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags, ComPtr<ID3D12Resource>& out) {
        D3D12_HEAP_PROPERTIES heap{type};
        D3D12_RESOURCE_DESC about{D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags};
        return device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &about, state, nullptr, IID_PPV_ARGS(out.ReleaseAndGetAddressOf()));
    }

    bool submit(const char* what) {
        HRESULT result = list->Close();
        if (SUCCEEDED(result)) {
            ID3D12CommandList* lists[] = {list.Get()};
            queue->ExecuteCommandLists(1, lists);
            result = queue->Signal(fence.Get(), ++last);
        }
        if (SUCCEEDED(result) && fence->GetCompletedValue() < last) {
            result = fence->SetEventOnCompletion(last, event);
            if (SUCCEEDED(result) && WaitForSingleObject(event, 20000) != WAIT_OBJECT_0) result = E_FAIL;
        }
        if (SUCCEEDED(result)) result = device->GetDeviceRemovedReason();
        if (SUCCEEDED(result)) result = allocator->Reset();
        if (SUCCEEDED(result)) result = list->Reset(allocator.Get(), nullptr);
        return check(what, result);
    }

    void turn(ID3D12Resource* one, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Transition = {one, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
        list->ResourceBarrier(1, &barrier);
    }

    bool create(const Shape& shape, ComPtr<ID3D12Resource>& out) {
        const D3D12_RESOURCE_DESC about = shape.about();
        const D3D12_RESOURCE_ALLOCATION_INFO needs = device->GetResourceAllocationInfo(0, 1, &about);
        if (shape.place == Place::OWN) {
            const D3D12_HEAP_PROPERTIES usual{D3D12_HEAP_TYPE_DEFAULT};
            return check(shape.name, device->CreateCommittedResource(&usual, D3D12_HEAP_FLAG_NONE, &about, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&out)));
        }
        const bool large = shape.place == Place::LARGE_HEAP;
        const D3D12_HEAP_DESC heap{large ? 24 * MB + needs.SizeInBytes : needs.SizeInBytes, {D3D12_HEAP_TYPE_DEFAULT}, 0, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES};
        heaps.emplace_back();
        return check("a heap", device->CreateHeap(&heap, IID_PPV_ARGS(&heaps.back()))) &&
               check(shape.name, device->CreatePlacedResource(heaps.back().Get(), large ? 8 * MB : 0, &about, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&out)));
    }

    static void block(const Shape& shape, BYTE* at, UINT code) {
        UINT half[4]{};
        if (shape.kind() == 2) half[0] = code | 0xff000000u;
        else if (shape.kind() == 1) half[0] = code & 0xff, half[2] = code >> 8;
        else if (shape.bytes() == 8) half[0] = code;
        else half[2] = code;
        memcpy(at, half, shape.bytes());
    }

    // As a game does it: all levels, from a buffer laid out as DirectX says. [level] on is what they show, for one that grows.
    UINT64 fill(const Shape& shape, ID3D12Resource* into, UINT seed, UINT64 at, UINT shown = 0, UINT levels = ~0u) {
        const D3D12_RESOURCE_DESC about = shape.about();
        const UINT count = UINT(shape.levels) * shape.layers;
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> places(count);
        std::vector<UINT> rows(count);
        std::vector<UINT64> widths(count);
        UINT64 all = 0;
        device->GetCopyableFootprints(&about, 0, count, at, places.data(), rows.data(), widths.data(), &all);
        if (!check("room to upload", at + all <= ROOM)) return at;
        for (UINT i = 0; i < count; i++) {
            const UINT level = i % shape.levels, layer = i / shape.levels;
            if (level >= levels) continue;
            const UINT across = UINT(widths[i] / shape.bytes());
            for (UINT y = 0; y < rows[i]; y++)
                for (UINT x = 0; x < across; x++)
                    block(shape, bytes + places[i].Offset + UINT64(y) * places[i].Footprint.RowPitch + x * shape.bytes(), mark(seed, level + shown, layer, x, y));
            D3D12_TEXTURE_COPY_LOCATION from{upload.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, to{into, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            from.PlacedFootprint = places[i];
            to.SubresourceIndex = i;
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        }
        return (at + all + 65535) & ~65535ull;
    }

    struct Look {
        const Shape* shape;
        UINT first, count, less, level;  // of the view, what is left out, and the level that is compared
    };
    std::vector<Look> looks;

    // Looks at [count] levels from [first] on, all of them.
    void look(const Shape& shape, ID3D12Resource* at, UINT seed, UINT first, UINT count, UINT less) {
        D3D12_SHADER_RESOURCE_VIEW_DESC view{shape.format, D3D12_SRV_DIMENSION_TEXTURE2DARRAY, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, {}};
        view.Texture2DArray = {first, first + count == shape.levels ? ~0u : count, 0, shape.layers, 0, 0};
        const UINT begin = std::max(first, less), left = first + count > less ? first + count - begin : 1, entry = UINT(looks.size());
        D3D12_CPU_DESCRIPTOR_HANDLE place = views->GetCPUDescriptorHandleForHeapStart();
        place.ptr += SIZE_T(entry) * step;
        device->CreateShaderResourceView(at, &view, place);
        D3D12_GPU_DESCRIPTOR_HANDLE table = views->GetGPUDescriptorHandleForHeapStart();
        table.ptr += UINT64(entry) * step;
        list->SetComputeRootDescriptorTable(1, table);
        for (UINT level = 0; level < left && looks.size() < VIEWS; level++) {
            const UINT words[5] = {UINT(looks.size()), shape.kind(), seed, level, shape.longer()};
            list->SetComputeRoot32BitConstants(0, 5, words, 0);
            const UINT side = shape.side() * 8;
            list->Dispatch((std::max(shape.width >> (begin + level), 1u) + side - 1) / side, (std::max(shape.height >> (begin + level), 1u) + side - 1) / side, shape.layers);
            looks.push_back({&shape, first, count, less, level});
        }
    }

    void begin() {
        looks.clear();
        ID3D12DescriptorHeap* all[] = {views.Get()};
        list->SetDescriptorHeaps(1, all);
        list->SetComputeRootSignature(root.Get());
        list->SetPipelineState(comparing.Get());
        list->SetComputeRootUnorderedAccessView(2, found->GetGPUVirtualAddress());
    }

    void compare(const char* name) {
        turn(found.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyBufferRegion(readable.Get(), 0, found.Get(), 0, VIEWS * 16);
        // Empty for the next time.
        turn(found.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        memset(bytes + ROOM - VIEWS * 16, 0, VIEWS * 16);
        list->CopyBufferRegion(found.Get(), 0, upload.Get(), ROOM - VIEWS * 16, VIEWS * 16);
        turn(found.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        if (!submit(name)) return;
        const UINT* results = reinterpret_cast<const UINT*>(seen);
        UINT wrong = 0;
        UINT64 blocks = 0;
        for (UINT i = 0; i < looks.size(); i++, results += 4) {
            const Look& one = looks[i];
            const UINT from = std::max(one.first, one.less), left = one.first + one.count > one.less ? one.first + one.count - from : 1, at = from + one.level;
            const UINT side = one.shape->side();
            const UINT all = (std::max(one.shape->width >> at, 1u) + side - 1) / side * ((std::max(one.shape->height >> at, 1u) + side - 1) / side) * one.shape->layers;
            blocks += results[0];
            if (results[0] == all && !results[1] && results[2] == at && results[3] == left) continue;
            if (wrong++ < 6)
                printf("%s, %s, view %u+%u without %u, level %u: %u right and %u wrong of %u, is level %u instead of %u, %u levels instead of %u\n", name, one.shape->name, one.first,
                       one.count, one.less, one.level, results[0], results[1], all, results[2], at, results[3], left);
        }
        printf("%s: %zu levels, %llu blocks, %u levels wrong\n", name, looks.size(), blocks, wrong);
        check(name, !wrong);
    }

    void shapes() {
        const Shape all[] = {
            {"BC1 of 1024 in a small heap", DXGI_FORMAT_BC1_UNORM, 1024, 1024, 1, 11, Place::SMALL_HEAP, true},
            {"BC3 of 2048x1024", DXGI_FORMAT_BC3_UNORM, 2048, 1024, 1, 12, Place::OWN, true},
            {"BC5 of 512x1024 in a large heap", DXGI_FORMAT_BC5_UNORM, 512, 1024, 1, 5, Place::LARGE_HEAP, true},
            {"BC3 of 512 in three layers", DXGI_FORMAT_BC3_UNORM, 512, 512, 3, 10, Place::SMALL_HEAP, true},
            {"BC1 of 1024 in six layers", DXGI_FORMAT_BC1_UNORM, 1024, 1024, 6, 11, Place::LARGE_HEAP, true},
            {"BC1 of 256", DXGI_FORMAT_BC1_UNORM, 256, 256, 1, 9, Place::SMALL_HEAP, true},
            {"BC1 of 64", DXGI_FORMAT_BC1_UNORM, 64, 64, 1, 7, Place::SMALL_HEAP, true},
            {"BC5 of 640x360", DXGI_FORMAT_BC5_UNORM, 640, 360, 1, 3, Place::SMALL_HEAP, true},
            {"BC1 of 1024 with two levels", DXGI_FORMAT_BC1_UNORM, 1024, 1024, 1, 2, Place::OWN, true},
            {"BC3 of 1024 with one level", DXGI_FORMAT_BC3_UNORM, 1024, 1024, 1, 1, Place::SMALL_HEAP, true},
            {"BC1 of 1024 for two queues", DXGI_FORMAT_BC1_UNORM, 1024, 1024, 1, 11, Place::LARGE_HEAP, true, D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS},
            {"BC3 of 1024x512 for two queues", DXGI_FORMAT_BC3_UNORM, 1024, 512, 1, 11, Place::OWN, true, D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS},
            {"plain colors of 1024", DXGI_FORMAT_R8G8B8A8_UNORM, 1024, 1024, 1, 11, Place::SMALL_HEAP, false},
        };
        constexpr UINT COUNT = UINT(sizeof(all) / sizeof(all[0]));
        ComPtr<ID3D12Resource> pictures[COUNT], copies[COUNT];
        const double before = used();
        double plain = 0;
        for (UINT i = 0; i < COUNT; i++) {
            const D3D12_RESOURCE_DESC about = all[i].about();
            plain += double(device->GetResourceAllocationInfo(0, 1, &about).SizeInBytes) / MB;
            if (!create(all[i], pictures[i]) || !create(all[i], copies[i])) return;
        }
        const double takes = used() - before;
        UINT64 at = 0;
        for (UINT i = 0; i < COUNT; i++) {
            at = fill(all[i], pictures[i].Get(), i + 1, at);
            turn(pictures[i].Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
            // Every second one as a whole, the others level by level.
            if (i % 2) list->CopyResource(copies[i].Get(), pictures[i].Get());
            for (UINT j = 0; j < UINT(all[i].levels) * all[i].layers && i % 2 == 0; j++) {
                D3D12_TEXTURE_COPY_LOCATION from{pictures[i].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, to{copies[i].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
                from.SubresourceIndex = to.SubresourceIndex = j;
                list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            }
            turn(pictures[i].Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            turn(copies[i].Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        }
        if (!submit("fill them")) return;
        for (auto* set : {pictures, copies}) {
            begin();
            for (UINT i = 0; i < COUNT; i++) {
                const UINT less = all[i].less(limit), levels = all[i].levels;
                look(all[i], set[i].Get(), i + 1, 0, levels, less);
                if (levels > 1) look(all[i], set[i].Get(), i + 1, 1, levels - 1, less);
                if (levels > 1) look(all[i], set[i].Get(), i + 1, levels - 1, 1, less);
                look(all[i], set[i].Get(), i + 1, 0, 1, less);
            }
            compare(set == pictures ? "as filled" : "as copied");
        }
        back(all[0], pictures[0].Get(), 1);
        printf("textures: %.1f MB by what DirectX says, %.1f MB taken\n", plain * 2, takes);
        crowd();
    }

    // The layer takes memory for textures in pieces of 16 MB, so how much is saved only shows with many of them. A quarter of
    // these is left with a limit of 512: 24 MB in two pieces. Few textures say nothing: 0.9.12 judged by the ones above, which
    // had come to 26.7 MB on the first phone, one piece and the plain colors, and took that for a failure.
    void crowd() {
        const Shape one{"BC3 of 1024 in a crowd", DXGI_FORMAT_BC3_UNORM, 1024, 1024, 1, 11, Place::SMALL_HEAP, true};
        const D3D12_RESOURCE_DESC about = one.about();
        const double plain = 64 * double(device->GetResourceAllocationInfo(0, 1, &about).SizeInBytes) / MB, before = used();
        std::vector<ComPtr<ID3D12Resource>> all(64);
        for (auto& texture : all)
            if (!create(one, texture)) return;
        const double takes = used() - before;
        printf("a crowd: %.1f MB by what DirectX says, %.1f MB taken\n", plain, takes);
        // The first ones may find room in a piece that is there already.
        if (saves && limit == 512) check("less memory", takes > 0 && takes < plain * 0.6);
        if (!limit && !ceiling) check("whole ones take all of it", takes > plain * 0.8);
    }

    // The chip gives a level back to the program.
    void back(const Shape& shape, ID3D12Resource* from, UINT seed) {
        const D3D12_RESOURCE_DESC about = shape.about();
        turn(from, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
        for (UINT level = 0; level < 4; level++) {
            D3D12_TEXTURE_COPY_LOCATION source{from, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, to{readable.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            source.SubresourceIndex = level;
            device->GetCopyableFootprints(&about, level, 1, 0, &to.PlacedFootprint, nullptr, nullptr, nullptr);
            list->CopyTextureRegion(&to, 0, 0, 0, &source, nullptr);
            if (!submit("give a level back")) return;
            if (level < shape.less(limit)) continue;
            UINT wrong = 0;
            BYTE wanted[16];
            for (UINT y = 0; y < (shape.height >> level) / 4; y++)
                for (UINT x = 0; x < (shape.width >> level) / 4; x++) {
                    block(shape, wanted, mark(seed, level, 0, x, y));
                    wrong += memcmp(seen + UINT64(y) * to.PlacedFootprint.Footprint.RowPitch + x * shape.bytes(), wanted, shape.bytes()) != 0;
                }
            check("a level that was given back", !wrong);
        }
    }

    // How many levels are left out of one that the layer decides about by itself. Told by the view.
    UINT lessOf(const Shape& shape, ID3D12Resource* at) {
        begin();
        D3D12_SHADER_RESOURCE_VIEW_DESC view{shape.format, D3D12_SRV_DIMENSION_TEXTURE2DARRAY, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, {}};
        view.Texture2DArray = {0, ~0u, 0, 1, 0, 0};
        device->CreateShaderResourceView(at, &view, views->GetCPUDescriptorHandleForHeapStart());
        list->SetComputeRootDescriptorTable(1, views->GetGPUDescriptorHandleForHeapStart());
        const UINT words[5] = {VIEWS - 1, shape.kind(), 0, 0, shape.longer()};
        list->SetComputeRoot32BitConstants(0, 5, words, 0);
        list->Dispatch(1, 1, 1);
        turn(found.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
        list->CopyBufferRegion(readable.Get(), 0, found.Get(), (VIEWS - 1) * 16, 16);
        turn(found.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
        memset(bytes + ROOM - 16, 0, 16);
        list->CopyBufferRegion(found.Get(), (VIEWS - 1) * 16, upload.Get(), ROOM - 16, 16);
        turn(found.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        return submit("ask a texture") ? reinterpret_cast<const UINT*>(seen)[2] : 0;
    }

    // As a large game brings its textures, each in a heap of its own.
    void many() {
        const Shape kinds[] = {
            {"BC3 of 1024", DXGI_FORMAT_BC3_UNORM, 1024, 1024, 1, 11, Place::SMALL_HEAP, true},
            {"BC1 of 512", DXGI_FORMAT_BC1_UNORM, 512, 512, 1, 10, Place::SMALL_HEAP, true},
            {"BC3 of 256", DXGI_FORMAT_BC3_UNORM, 256, 256, 1, 9, Place::SMALL_HEAP, true},
            {"BC1 of 128", DXGI_FORMAT_BC1_UNORM, 128, 128, 1, 8, Place::SMALL_HEAP, true},
        };
        constexpr UINT COUNT = 480;
        std::vector<ComPtr<ID3D12Resource>> all(COUNT);
        std::vector<UINT> less(COUNT);
        const double before = used();
        double plain = 0;
        for (UINT i = 0; i < COUNT; i++) {
            const Shape& shape = kinds[i % 4];
            const D3D12_RESOURCE_DESC about = shape.about();
            plain += double(device->GetResourceAllocationInfo(0, 1, &about).SizeInBytes) / MB;
            if (!create(shape, all[i])) return;
            fill(shape, all[i].Get(), i, 0);
            turn(all[i].Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            if (!submit("fill one")) return;
            // Now and then one moves to a new place, with all its levels.
            ComPtr<ID3D12Resource> moved;
            if (i >= COUNT / 2 && i % 24 < 3) {
                if (!create(shape, moved)) return;
                turn(all[i].Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
                list->CopyResource(moved.Get(), all[i].Get());
                turn(moved.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                if (!submit("move one")) return;
                all[i].Swap(moved);
            }
            less[i] = lessOf(shape, all[i].Get());
        }
        const double takes = used() - before;
        printf("before the textures: %.0f MB\n", before);
        UINT counts[4][4]{};
        for (UINT i = 0; i < COUNT; i++) counts[i % 4][std::min(less[i], 3u)]++;
        for (UINT i = 0; i < 4; i++) printf("%s: %u whole, %u without one level, %u without two, %u without three\n", kinds[i].name, counts[i][0], counts[i][1], counts[i][2], counts[i][3]);
        for (UINT start = 0; start < COUNT; start += 240) {
            begin();
            for (UINT i = start; i < start + 240; i++) look(kinds[i % 4], all[i].Get(), i, 0, kinds[i % 4].levels, less[i]);
            compare("many textures");
        }
        printf("many textures: %.0f MB by what DirectX says, %.0f MB taken\n", plain, takes);
        check("small ones stay whole", counts[3][0] == COUNT / 4);
        if (ceiling) {
            check("the first stay whole", !less[0] && !less[1] && !less[2]);
            check("later ones without one level", counts[0][1] > 20 && counts[1][1] > 20 && counts[2][1] > 20);
            check("the last ones as well", less[COUNT - 4] == 1 && less[COUNT - 3] == 1 && less[COUNT - 2] == 1);
            check("never without two", !counts[0][2] && !counts[1][2] && !counts[2][2] && !counts[0][3] && !counts[1][3] && !counts[2][3]);
            if (saves) check("less memory with a ceiling", takes < plain * 0.8);
        } else if (!limit) {
            check("all stay whole", counts[0][0] == COUNT / 4 && counts[1][0] == COUNT / 4 && counts[2][0] == COUNT / 4);
        }
    }

    // Some games make a texture larger by copying all levels of the old one into a new one and adding a level.
    void grow() {
        const Shape sizes[] = {
            {"BC1 of 256", DXGI_FORMAT_BC1_UNORM, 256, 256, 1, 9, Place::SMALL_HEAP, true},
            {"BC1 of 512", DXGI_FORMAT_BC1_UNORM, 512, 512, 1, 10, Place::SMALL_HEAP, true},
            {"BC1 of 1024", DXGI_FORMAT_BC1_UNORM, 1024, 1024, 1, 11, Place::SMALL_HEAP, true},
            {"BC1 of 2048", DXGI_FORMAT_BC1_UNORM, 2048, 2048, 1, 12, Place::SMALL_HEAP, true},
        };
        constexpr UINT STEPS = 4, COUNT = 40;
        std::vector<ComPtr<ID3D12Resource>> newest(COUNT), old;
        std::vector<UINT> less(COUNT);
        for (UINT i = 0; i < COUNT; i++) {
            for (UINT size = 0; size < STEPS; size++) {
                // The seed of a level belongs to its size, so that it is the same in the old and the new texture.
                ComPtr<ID3D12Resource> next;
                if (!create(sizes[size], next)) return;
                if (!size) {
                    fill(sizes[0], next.Get(), i, 0, STEPS - 1);
                } else {
                    for (UINT level = 0; level + 1 < sizes[size].levels; level++) {
                        D3D12_TEXTURE_COPY_LOCATION from{newest[i].Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, to{next.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
                        from.SubresourceIndex = level;
                        to.SubresourceIndex = level + 1;
                        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
                    }
                    fill(sizes[size], next.Get(), i, 0, STEPS - 1 - size, 1);
                }
                turn(next.Get(), D3D12_RESOURCE_STATE_COPY_DEST, size + 1 < STEPS ? D3D12_RESOURCE_STATE_COPY_SOURCE : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                if (!submit("let it grow")) return;
                old.push_back(newest[i]);
                newest[i] = next;
            }
            less[i] = lessOf(sizes[STEPS - 1], newest[i].Get());
        }
        begin();
        for (UINT i = 0; i < COUNT; i++) look(sizes[STEPS - 1], newest[i].Get(), i, 0, sizes[STEPS - 1].levels, less[i]);
        compare("textures that grew");
        printf("textures that grew: without %u to %u levels\n", *std::min_element(less.begin(), less.end()), *std::max_element(less.begin(), less.end()));
        if (limit) check("within the limit", *std::min_element(less.begin(), less.end()) == sizes[STEPS - 1].less(limit));
        if (ceiling) check("smaller in the end", less.back() >= 1);
    }
};

}  // namespace

int testFewer(IDXGIAdapter1* adapter, const char* what) {
    Fewer().go(adapter, what);
    printf("fewer=%s\n", bad ? "failed" : "ok");
    return bad;
}
