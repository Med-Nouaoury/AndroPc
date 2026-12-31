// Part of gfxtest64.exe: "gfxtest64.exe later". DirectX 12 games ask for large pieces of memory to bring data to the graphics chip,
// and for lists of a million textures, and use a small part of both. The app's own graphics driver gives such memory where and
// when it is touched (engine/later.h). This uses such memory in all the ways that could go wrong with that: many
// threads at once, after the chip has already read it empty, and by reading files straight into it. With PLAYCREST_LATER=1 it also
// wants to see that the memory really was saved.
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <psapi.h>
#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <thread>
#include <vector>
#include <wrl/client.h>

namespace many {
#include "later_many.h"
}

using Microsoft::WRL::ComPtr;

namespace {

constexpr UINT64 MB = 1 << 20, SLICE = 64 * MB, WHOLE = 256 * MB;
constexpr UINT THREADS = 8, LIST = 1000000, READS = 8;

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

UINT64 mark(UINT64 word) { return (word + 1) * 0x9e3779b97f4a7c15ull; }

class Later {
public:
    // Only whether what the chip writes to is there before: with a driver that shows it, see PLAYCREST_SHADOW in native/missing_test.cpp.
    bool onlyTouched = false;

    void go(IDXGIAdapter1* adapter) {
        char value[8]{};
        saves = GetEnvironmentVariableA("PLAYCREST_LATER", value, sizeof(value)) == 1 && value[0] == '1';
        adapter->QueryInterface(IID_PPV_ARGS(&card));
        if (!check("device", D3D12CreateDevice(adapter, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) return;
        D3D12_COMMAND_QUEUE_DESC direct{};
        if (!check("queue", device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue))) ||
            !check("fence", device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence))) ||
            !check("allocator", device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
            !check("list", device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list))) ||
            !check("readable", buffer(SLICE, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE, readable)) ||
            !check("read", readable->Map(0, nullptr, reinterpret_cast<void**>(&seen)))) return;
        event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (bad) return;
        chip();
        heaps();
        if (onlyTouched) return itself();
        threads();
        // All of them, also when one has failed: a phone is asked only once in a while, and has to tell everything then.
        files();
        lists();
        again();
        itself();
    }

private:
    ComPtr<IDXGIAdapter3> card;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    ComPtr<ID3D12Resource> readable;
    BYTE* seen = nullptr;
    HANDLE event = nullptr;
    UINT64 last = 0;
    bool saves = false;

    // MB of graphics memory that this program has. A phone has one memory for everything, and names it twice: as the card's and
    // as the rest. It counts once here.
    double used() {
        DXGI_QUERY_VIDEO_MEMORY_INFO own{}, rest{};
        if (!card || FAILED(card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &own))) return 0;
        const bool two = SUCCEEDED(card->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &rest)) &&
                         (rest.AvailableForReservation != own.AvailableForReservation || rest.CurrentUsage != own.CurrentUsage);
        return double(own.CurrentUsage + (two ? rest.CurrentUsage : 0)) / MB;
    }

    // MB of ordinary memory that it really uses.
    static double resident() {
        PROCESS_MEMORY_COUNTERS counters{};
        GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters));
        return double(counters.WorkingSetSize) / MB;
    }

    // MB of ordinary memory that Windows has promised it.
    static double promised() {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters));
        return double(counters.PrivateUsage) / MB;
    }

    HRESULT buffer(UINT64 size, D3D12_HEAP_TYPE type, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags, ComPtr<ID3D12Resource>& out) {
        D3D12_HEAP_PROPERTIES heap{type};
        D3D12_RESOURCE_DESC about{D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, flags};
        return device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &about, state, nullptr, IID_PPV_ARGS(out.ReleaseAndGetAddressOf()));
    }

    // A heap that is like one for uploads, but by another name: the chip may write there too.
    static D3D12_HEAP_PROPERTIES otherName() { return {D3D12_HEAP_TYPE_CUSTOM, D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE, D3D12_MEMORY_POOL_L0, 0, 0}; }

    HRESULT submit() {
        HRESULT result = list->Close();
        if (FAILED(result)) return result;
        ID3D12CommandList* lists[] = {list.Get()};
        queue->ExecuteCommandLists(1, lists);
        result = queue->Signal(fence.Get(), ++last);
        if (SUCCEEDED(result) && fence->GetCompletedValue() < last) {
            result = fence->SetEventOnCompletion(last, event);
            if (SUCCEEDED(result) && WaitForSingleObject(event, 20000) != WAIT_OBJECT_0) result = E_FAIL;
        }
        if (SUCCEEDED(result)) result = device->GetDeviceRemovedReason();
        if (SUCCEEDED(result)) result = allocator->Reset();
        return SUCCEEDED(result) ? list->Reset(allocator.Get(), nullptr) : result;
    }

    // Has the chip copy a part to where we can read it.
    bool fetch(ID3D12Resource* from, UINT64 offset, UINT64 size) {
        list->CopyBufferRegion(readable.Get(), 0, from, offset, size);
        return check("copy", submit());
    }

    // Without touching ours: every word is a mark or, in pieces that nobody has touched, nothing.
    void compare(const char* name, ID3D12Resource* from, bool all) {
        UINT64 wrong = 0, marks = 0;
        for (UINT64 slice = 0; slice < WHOLE; slice += SLICE) {
            if (!fetch(from, slice, SLICE)) return;
            const UINT64* words = reinterpret_cast<const UINT64*>(seen);
            for (UINT64 i = 0; i < SLICE / 8; i++) {
                if (!words[i]) continue;
                marks++;
                if (words[i] != mark(slice / 8 + i) || (!all && (slice + i * 8) / MB % 3 == 0)) wrong++;
            }
        }
        printf("%s: %llu marks, %llu wrong\n", name, marks, wrong);
        check(name, !wrong && marks == written);
    }

    UINT64 written = 0;

    // Every thread writes its own words, but all of them go through the same pieces at the same time.
    void write(UINT64* words, bool rest) {
        std::vector<std::thread> all;
        std::vector<UINT64> counts(THREADS);
        for (UINT thread = 0; thread < THREADS; thread++) all.emplace_back([&, thread] {
            for (UINT64 piece = 0; piece < WHOLE / MB; piece++) {
                if ((piece % 3 == 0) != rest) continue;
                for (UINT64 word = piece * MB / 8 + thread; word < (piece + 1) * MB / 8; word += 8 * THREADS + thread * 64) {
                    // Words of two threads never meet, because each thread has its own remainder.
                    const UINT64 mine = word / THREADS * THREADS + thread;
                    if (words[mine]) continue;
                    words[mine] = mark(mine);
                    counts[thread]++;
                }
            }
        });
        for (auto& one : all) one.join();
        for (UINT64 count : counts) written += count;
    }

    void threads() {
        ComPtr<ID3D12Resource> ours;
        const double before = used();
        void* memory = nullptr;
        if (!check("large buffer", buffer(WHOLE, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, ours)) ||
            !check("write", ours->Map(0, nullptr, &memory))) return;
        const double empty = used();
        compare("empty", ours.Get(), false);
        write(static_cast<UINT64*>(memory), false);
        const double part = used();
        compare("many threads", ours.Get(), false);
        // The chip has read the rest as empty until now.
        write(static_cast<UINT64*>(memory), true);
        const double full = used();
        compare("after it was read", ours.Get(), true);
        printf("256 MB to write: takes %.0f MB empty, %.0f MB two thirds used, %.0f MB full\n", empty - before, part - before, full - before);
        check("counted once", full - before > 240 && full - before < 300);
        if (saves) check("given later", empty - before < 16 && part - before > 100 && part - before < 200);
        // With the next large one, the layer writes down how the game has used this one until now.
        ComPtr<ID3D12Resource> next;
        check("the next one", buffer(WHOLE, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, next));
    }

    // The chip writes in all the ways that DirectX has to where nobody has written, in a large heap as games ask for it.
    void chip() {
        D3D12_HEAP_DESC about{WHOLE, otherName(), 0, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS};
        ComPtr<ID3D12Heap> heap;
        ComPtr<ID3D12Resource> ours, marks, picture, whole, open;
        ComPtr<ID3D12QueryHeap> times;
        ComPtr<ID3D12GraphicsCommandList2> more;
        const double before = used();
        D3D12_RESOURCE_DESC shape{D3D12_RESOURCE_DIMENSION_BUFFER, 0, WHOLE, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
        BYTE *memory = nullptr, *copy = nullptr, *written4 = nullptr, *words = nullptr;
        if (!check("a heap by another name", device->CreateHeap(&about, IID_PPV_ARGS(&heap))) ||
            !check("a buffer in it", device->CreatePlacedResource(heap.Get(), 0, &shape, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&ours))) ||
            !check("write to it", ours->Map(0, nullptr, reinterpret_cast<void**>(&memory)))) return;
        const double empty = used();
        const D3D12_HEAP_PROPERTIES other = otherName(), usual{D3D12_HEAP_TYPE_DEFAULT};
        shape.Width = 8 * MB;
        if (!check("a whole one", device->CreateCommittedResource(&other, D3D12_HEAP_FLAG_NONE, &shape, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&whole))) ||
            !check("write to the whole one", whole->Map(0, nullptr, reinterpret_cast<void**>(&copy))) ||
            !check("marks", buffer(8 * MB, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, marks)) ||
            !check("write marks", marks->Map(0, nullptr, reinterpret_cast<void**>(&words)))) return;
        shape.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        if (!check("an open one", device->CreateCommittedResource(&other, D3D12_HEAP_FLAG_NONE, &shape, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&open))) ||
            !check("write to the open one", open->Map(0, nullptr, reinterpret_cast<void**>(&written4)))) return;
        for (UINT64 i = 0; i < MB; i++) reinterpret_cast<UINT64*>(words)[i] = mark(i);
        D3D12_RESOURCE_DESC flat{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 512, 600, 1, 1, DXGI_FORMAT_R32G32_UINT, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
        const D3D12_QUERY_HEAP_DESC two{D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2, 0};
        if (!check("a picture", device->CreateCommittedResource(&usual, D3D12_HEAP_FLAG_NONE, &flat, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&picture))) ||
            !check("times", device->CreateQueryHeap(&two, IID_PPV_ARGS(&times))) || !check("commands", list.As(&more))) return;

        // Each at a place of its own that crosses from one piece of 1 MB into the next.
        const UINT64 COPY = 10 * MB - 64, TIMES = 50 * MB - 8, WORD = 71 * MB - 4, PICTURE = 91 * MB - 1024, ROW = 4096;
        list->CopyBufferRegion(ours.Get(), COPY, marks.Get(), 0, 3 * MB);
        list->CopyResource(whole.Get(), marks.Get());
        const D3D12_PLACED_SUBRESOURCE_FOOTPRINT from{0, {flat.Format, 512, 600, 1, UINT(ROW)}}, to{PICTURE, {flat.Format, 512, 600, 1, UINT(ROW)}};
        D3D12_TEXTURE_COPY_LOCATION image{picture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, source{marks.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, target{ours.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
        source.PlacedFootprint = from, target.PlacedFootprint = to;
        list->CopyTextureRegion(&image, 0, 0, 0, &source, nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Transition = {picture.Get(), 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1, &barrier);
        list->CopyTextureRegion(&target, 0, 0, 0, &image, nullptr);
        list->EndQuery(times.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0);
        list->EndQuery(times.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 1);
        list->ResolveQueryData(times.Get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, ours.Get(), TIMES);
        const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER word[2] = {{ours->GetGPUVirtualAddress() + WORD, 0x12345678}, {ours->GetGPUVirtualAddress() + WORD + 4, 0x9abcdef0}};
        more->WriteBufferImmediate(2, word, nullptr);
        if (!check("the chip writes", submit())) return;

        if (onlyTouched) {
            const auto there = [](const BYTE* at) {
                MEMORY_BASIC_INFORMATION known{};
                return VirtualQuery(at, &known, sizeof(known)) && known.State == MEM_COMMIT;
            };
            UINT pieces = 0;
            for (UINT64 at = 0; at < WHOLE; at += MB) pieces += there(memory + at);
            printf("the chip writes: %u pieces there before\n", pieces);
            check("a copied part", there(memory + COPY) && there(memory + COPY + MB) && there(memory + COPY + 2 * MB) && there(memory + COPY + 3 * MB - 1));
            check("times that are kept", there(memory + TIMES) && there(memory + TIMES + 15));
            check("a single word", there(memory + WORD) && there(memory + WORD + 7));
            check("a picture's rows", there(memory + PICTURE) && there(memory + PICTURE + MB) && there(memory + PICTURE + 2 * MB) && there(memory + PICTURE + 600 * ROW - 1));
            // The heap may begin a little inside of a piece.
            check("nothing else", pieces >= 9 && pieces <= 14);
            for (UINT64 at = 0; at < 8 * MB; at += MB) check("all of the whole one", there(copy + at)), check("all of the open one", there(written4 + at));
            return;
        }
        const double after = used();
        UINT64 wrong = memcmp(memory + COPY, words, 3 * MB) != 0;
        check("a copied part", !wrong);
        check("a whole copy", !memcmp(copy, words, 8 * MB));
        for (UINT64 row = 0; row < 600; row++) wrong += memcmp(memory + PICTURE + row * ROW, words + row * ROW, ROW) != 0;
        check("a picture's rows", !wrong);
        UINT64 time[2]{};
        memcpy(time, memory + TIMES, sizeof(time));
        check("times that are kept", time[0] && time[1] >= time[0]);
        UINT both[2]{};
        memcpy(both, memory + WORD, sizeof(both));
        check("a single word", both[0] == 0x12345678 && both[1] == 0x9abcdef0);
        printf("a heap by another name: takes %.0f MB empty, %.0f MB more with what the chip wrote\n", empty - before, after - empty);
        if (saves) check("another name given later", empty - before < 16);
    }

    // Games take large heaps for the chip long before they use them. Whatever is placed in one has to have memory: a picture, a
    // buffer, and tiles of a larger thing.
    void heaps() {
        D3D12_FEATURE_DATA_D3D12_OPTIONS can{};
        if (!check("what the card can do", device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &can, sizeof(can)))) return;
        const bool both = can.ResourceHeapTier >= D3D12_RESOURCE_HEAP_TIER_2, tiled = both && can.TiledResourcesTier >= D3D12_TILED_RESOURCES_TIER_1;
        constexpr UINT64 SIZE = 3 * MB, TILE = 65536, PICTURE = 10 * MB - TILE, BUFFER = 50 * MB - TILE, TILES = 100 * MB - 2 * TILE;
        constexpr UINT ROW = 4096, COUNT = 40;
        D3D12_HEAP_DESC about{WHOLE, {D3D12_HEAP_TYPE_DEFAULT}, 0, both ? D3D12_HEAP_FLAG_NONE : D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES};
        ComPtr<ID3D12Resource> marks;
        UINT64* words = nullptr;
        if (!check("marks for heaps", buffer(SIZE, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, marks)) ||
            !check("write them", marks->Map(0, nullptr, reinterpret_cast<void**>(&words)))) return;
        for (UINT64 i = 0; i < SIZE / 8; i++) words[i] = mark(i * 5 + 1);
        const double before = used();
        {
            ComPtr<ID3D12Heap> heap;
            if (!check("a heap for the chip", device->CreateHeap(&about, IID_PPV_ARGS(&heap)))) return;
            const double empty = used();
            ComPtr<ID3D12Resource> picture, plain, large;
            const D3D12_RESOURCE_DESC flat{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, 512, 600, 1, 1, DXGI_FORMAT_R32G32_UINT, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_NONE};
            D3D12_RESOURCE_DESC line{D3D12_RESOURCE_DIMENSION_BUFFER, 0, SIZE, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE};
            if (!check("a picture in it", device->CreatePlacedResource(heap.Get(), PICTURE, &flat, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&picture)))) return;
            if (both && !check("a buffer for the chip", device->CreatePlacedResource(heap.Get(), BUFFER, &line, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&plain)))) return;
            if (tiled) {
                line.Width = 16 * MB;
                if (!check("a buffer of tiles", device->CreateReservedResource(&line, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&large)))) return;
                // Every second tile of it, from tiles of the heap that lie side by side.
                std::vector<D3D12_TILED_RESOURCE_COORDINATE> where(COUNT);
                std::vector<D3D12_TILE_REGION_SIZE> one(COUNT);
                for (UINT i = 0; i < COUNT; i++) where[i].X = i * 2, one[i].NumTiles = 1;
                const UINT from = UINT(TILES / TILE), count = COUNT;
                queue->UpdateTileMappings(large.Get(), COUNT, where.data(), one.data(), heap.Get(), 1, nullptr, &from, &count, D3D12_TILE_MAPPING_FLAG_NONE);
            }
            const double part = used();
            const D3D12_PLACED_SUBRESOURCE_FOOTPRINT rows{0, {flat.Format, 512, 600, 1, ROW}};
            D3D12_TEXTURE_COPY_LOCATION image{picture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, source{marks.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, target{readable.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            source.PlacedFootprint = target.PlacedFootprint = rows;
            list->CopyTextureRegion(&image, 0, 0, 0, &source, nullptr);
            if (both) list->CopyBufferRegion(plain.Get(), 0, marks.Get(), 0, SIZE);
            for (UINT i = 0; tiled && i < COUNT; i++) list->CopyBufferRegion(large.Get(), i * 2 * TILE, marks.Get(), i * TILE, TILE);
            D3D12_RESOURCE_BARRIER barrier{};
            for (ID3D12Resource* one : {picture.Get(), plain.Get(), large.Get()}) {
                if (!one) continue;
                barrier.Transition = {one, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE};
                list->ResourceBarrier(1, &barrier);
            }
            list->CopyTextureRegion(&target, 0, 0, 0, &image, nullptr);
            if (both) list->CopyBufferRegion(readable.Get(), 4 * MB, plain.Get(), 0, SIZE);
            for (UINT i = 0; tiled && i < COUNT; i++) list->CopyBufferRegion(readable.Get(), 8 * MB + i * TILE, large.Get(), i * 2 * TILE, TILE);
            if (!check("use what is placed", submit())) return;
            // With the stand-in of missing_test.cpp that shows what is touched, nothing arrives.
            const BYTE* wanted = reinterpret_cast<const BYTE*>(words);
            UINT64 wrong = 0;
            for (UINT64 row = 0; row < 600; row++) wrong += memcmp(seen + row * ROW, wanted + row * ROW, ROW) != 0;
            check("a placed picture", onlyTouched || !wrong);
            check("a placed buffer", onlyTouched || !both || !memcmp(seen + 4 * MB, wanted, SIZE));
            check("placed tiles", onlyTouched || !tiled || !memcmp(seen + 8 * MB, wanted, COUNT * TILE));
            printf("a heap for the chip: takes %.0f MB empty, %.0f MB more with a picture%s%s\n", empty - before, part - empty, both ? ", a buffer" : "", tiled ? ", tiles" : "");
            if (saves && !onlyTouched) check("a heap given later", empty - before < 16 && part - empty > 1 && part - empty < 32);
        }
        // DirectX may keep a heap until the next commands are done.
        if (!check("after the heap", submit())) return;
        printf("after the heap: %.0f MB more\n", used() - before);
        if (saves && !onlyTouched) check("a heap that is gone", used() - before < 16);

        // Or one large buffer, which they fill little by little. Its memory comes with the first copy to each place.
        const UINT64 AT = 33 * MB - 64, NOTHING = 200 * MB;
        const double known = used();
        {
            ComPtr<ID3D12Resource> vast;
            if (!check("a large buffer for the chip", buffer(WHOLE, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE, vast))) return;
            const double empty = used() - known;
            list->CopyBufferRegion(vast.Get(), AT, marks.Get(), 0, SIZE);
            // The same place once more, in small steps.
            for (UINT64 i = 0; i < 1000; i++) list->CopyBufferRegion(vast.Get(), AT + i * 1024, marks.Get(), i * 1024, 1024);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {vast.Get(), 0, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1, &barrier);
            list->CopyBufferRegion(readable.Get(), 0, vast.Get(), AT, SIZE);
            list->CopyBufferRegion(readable.Get(), 4 * MB, vast.Get(), NOTHING, SIZE);
            if (!check("use the large buffer", submit())) return;
            const double part = used() - known;
            UINT64 others = 0;
            for (UINT64 i = 0; i < SIZE / 8; i++) others += reinterpret_cast<const UINT64*>(seen + 4 * MB)[i] != 0;
            check("what was copied to it", onlyTouched || !memcmp(seen, words, SIZE));
            check("nothing elsewhere", onlyTouched || !others);
            printf("a large buffer for the chip: takes %.0f MB empty, %.0f MB with 3 MB in it\n", empty, part);
            if (saves && !onlyTouched) check("a large buffer given later", empty < 16 && part < 24);
        }
        if (!check("after the large buffer", submit())) return;
        if (saves && !onlyTouched) check("a large buffer that is gone", used() - known < 16);
        views(known);
    }

    // One that the chip's own programs may write to. Its memory comes with the views for that, and only as much as they show.
    void views(double known) {
        const UINT64 AT = 100 * MB + 64 * 1024, MANY = 3 * MB / 4;
        ComPtr<ID3D12Resource> open;
        ComPtr<ID3D12DescriptorHeap> seenByChip, plain;
        D3D12_DESCRIPTOR_HEAP_DESC about{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
        if (!check("a view that the chip sees", device->CreateDescriptorHeap(&about, IID_PPV_ARGS(&seenByChip)))) return;
        about.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (!check("the same view", device->CreateDescriptorHeap(&about, IID_PPV_ARGS(&plain))) ||
            !check("a large buffer to write to", buffer(WHOLE, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, open))) return;
        const double empty = used() - known;
        D3D12_UNORDERED_ACCESS_VIEW_DESC view{DXGI_FORMAT_R32_TYPELESS, D3D12_UAV_DIMENSION_BUFFER, {}};
        view.Buffer = {AT / 4, UINT(MANY), 0, 0, D3D12_BUFFER_UAV_FLAG_RAW};
        device->CreateUnorderedAccessView(open.Get(), nullptr, &view, seenByChip->GetCPUDescriptorHandleForHeapStart());
        device->CreateUnorderedAccessView(open.Get(), nullptr, &view, plain->GetCPUDescriptorHandleForHeapStart());
        ID3D12DescriptorHeap* heaps[] = {seenByChip.Get()};
        list->SetDescriptorHeaps(1, heaps);
        const UINT value[4] = {0x5a5a1234, 0x5a5a1234, 0x5a5a1234, 0x5a5a1234};
        list->ClearUnorderedAccessViewUint(seenByChip->GetGPUDescriptorHandleForHeapStart(), plain->GetCPUDescriptorHandleForHeapStart(), open.Get(), value, 0, nullptr);
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Transition = {open.Get(), 0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE};
        list->ResourceBarrier(1, &barrier);
        list->CopyBufferRegion(readable.Get(), 0, open.Get(), AT, 3 * MB);
        list->CopyBufferRegion(readable.Get(), 4 * MB, open.Get(), 200 * MB, 3 * MB);
        if (!check("write through a view", submit())) return;
        const double part = used() - known;
        UINT64 wrong = 0, others = 0;
        for (UINT64 i = 0; i < MANY; i++) wrong += reinterpret_cast<const UINT*>(seen)[i] != value[0], others += reinterpret_cast<const UINT*>(seen + 4 * MB)[i] != 0;
        check("what was written through it", onlyTouched || !wrong);
        check("nothing where no view is", onlyTouched || !others);
        printf("a large buffer to write to: takes %.0f MB empty, %.0f MB with a view of 3 MB\n", empty, part);
        if (saves && !onlyTouched) check("a buffer to write to given later", empty < 16 && part < 24);
    }

    // When the chip itself reads where it should write to, nobody else can know, and from then on every such buffer has all its memory.
    void itself() {
        D3D12_ROOT_PARAMETER parameter{};
        parameter.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        D3D12_ROOT_SIGNATURE_DESC layout{1, &parameter, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> bytes, error;
        ComPtr<ID3D12RootSignature> root;
        if (!check("its root signature text", D3D12SerializeRootSignature(&layout, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, &error)) ||
            !check("its root signature", device->CreateRootSignature(0, bytes->GetBufferPointer(), bytes->GetBufferSize(), IID_PPV_ARGS(&root)))) return;
        // An address without a view first: it says where the chip may begin to write, and not how much.
        ComPtr<ID3D12Resource> open;
        const auto another = [&] { return check("another one to write to", buffer(WHOLE, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, open)); };
        if (!another()) return;
        list->SetComputeRootSignature(root.Get());
        list->SetComputeRootUnorderedAccessView(0, open->GetGPUVirtualAddress() + 250 * MB);
        if (!check("an address", submit())) return;
        open.Reset();
        if (!check("after the address", submit())) return;

        const double before = used();
        if (!another()) return;
        const double empty = used() - before;
        D3D12_INDIRECT_ARGUMENT_DESC arguments[2]{};
        arguments[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_UNORDERED_ACCESS_VIEW;
        arguments[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
        const D3D12_COMMAND_SIGNATURE_DESC about{sizeof(D3D12_GPU_VIRTUAL_ADDRESS) + sizeof(D3D12_DISPATCH_ARGUMENTS) + 4, 2, arguments, 0};
        ComPtr<ID3D12CommandSignature> signature;
        // Not every driver can do it, but whoever asks for it may get it.
        const HRESULT result = device->CreateCommandSignature(&about, root.Get(), IID_PPV_ARGS(&signature));
        const double full = used() - before;
        printf("addresses that the chip finds: %08lx, takes %.0f MB before, %.0f MB after\n", static_cast<unsigned long>(result), empty, full);
        if (saves && !onlyTouched) check("all of it at once", empty < 16 && full > 240);
    }

    void files() {
        const UINT SIZE = 10 << 20, ODD = 77 * 8;
        std::vector<UINT64> plain(SIZE / 8);
        for (size_t i = 0; i < plain.size(); i++) plain[i] = mark(i * 3);
        char folder[MAX_PATH], name[MAX_PATH];
        if (!GetTempPathA(MAX_PATH, folder) || !GetTempFileNameA(folder, "pc", 0, name)) return void(check("a file's name", false));
        HANDLE file = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (!check("a file", file != INVALID_HANDLE_VALUE)) return;
        const auto wait = [&](BOOL started, OVERLAPPED& how) {
            DWORD count = 0;
            return (started || GetLastError() == ERROR_IO_PENDING) && GetOverlappedResult(file, &how, &count, TRUE) ? count : 0;
        };
        OVERLAPPED start{};
        check("write a file", wait(WriteFile(file, plain.data(), SIZE, nullptr, &start), start) == SIZE);

        ComPtr<ID3D12Resource> ours;
        BYTE* memory = nullptr;
        if (check("buffer for files", buffer(SLICE, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, ours)) &&
            check("write there", ours->Map(0, nullptr, reinterpret_cast<void**>(&memory)))) {
            memory[2 * MB] = 1;  // so that reading begins where memory is and goes on where none is
            OVERLAPPED first{}, second{};
            const DWORD one = wait(ReadFile(file, memory + 2 * MB + ODD, SIZE, nullptr, &first), first);
            const DWORD two = wait(ReadFile(file, memory + 30 * MB - ODD, SIZE, nullptr, &second), second);
            printf("files: %lu and %lu of %u bytes\n", one, two, SIZE);
            check("read a file", one == SIZE && two == SIZE);
            if (fetch(ours.Get(), 0, SLICE)) {
                check("a file's bytes", !memcmp(seen + 2 * MB + ODD, plain.data(), SIZE) && !memcmp(seen + 30 * MB - ODD, plain.data(), SIZE));
                check("nothing around it", !seen[MB] && !seen[13 * MB] && !seen[29 * MB] && !seen[41 * MB]);
            }
            // The other way round, from where nobody has written.
            OVERLAPPED third{};
            check("write from nothing", wait(WriteFile(file, memory + 50 * MB, 5000, nullptr, &third), third) == 5000);
        }
        CloseHandle(file);
    }

    void lists() {
        ComPtr<ID3D12DescriptorHeap> heap;
        D3D12_DESCRIPTOR_HEAP_DESC about{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, LIST, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE};
        const double before = used();
        if (!check("a list of a million", device->CreateDescriptorHeap(&about, IID_PPV_ARGS(&heap)))) return;
        const double empty = used(), plain = resident();
        // Games prepare entries in a list that only the processor sees, and copy them.
        ComPtr<ID3D12DescriptorHeap> prepared;
        about.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (!check("a second list", device->CreateDescriptorHeap(&about, IID_PPV_ARGS(&prepared)))) return;
        const double second = resident() - plain;

        ComPtr<ID3D12Resource> numbers, found;
        UINT* memory = nullptr;
        if (!check("numbers", buffer(4096, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, numbers)) ||
            !check("write numbers", numbers->Map(0, nullptr, reinterpret_cast<void**>(&memory))) ||
            !check("results", buffer(WHOLE, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, found))) return;
        // Near the end of a large one, so that only its address says where the chip writes.
        const UINT64 FAR_AWAY = 250 * MB + 4096;
        for (UINT i = 0; i < 1024; i++) memory[i] = 1000 + i;

        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, UINT_MAX, 0, 1, 0};
        D3D12_ROOT_PARAMETER parameters[3]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[0].Constants = {0, 0, READS};
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable = {1, &range};
        parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        D3D12_ROOT_SIGNATURE_DESC layout{3, parameters, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ComPtr<ID3DBlob> bytes, error;
        ComPtr<ID3D12RootSignature> root;
        ComPtr<ID3D12PipelineState> reading;
        if (!check("root signature text", D3D12SerializeRootSignature(&layout, D3D_ROOT_SIGNATURE_VERSION_1, &bytes, &error)) ||
            !check("root signature", device->CreateRootSignature(0, bytes->GetBufferPointer(), bytes->GetBufferSize(), IID_PPV_ARGS(&root)))) return;
        D3D12_COMPUTE_PIPELINE_STATE_DESC computes{};
        computes.pRootSignature = root.Get();
        computes.CS = {many::g_main, sizeof(many::g_main)};
        if (!check("pipeline", device->CreateComputePipelineState(&computes, IID_PPV_ARGS(&reading)))) return;

        const UINT step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        // DirectX does not say what is read through an entry that nobody has made. Only where the driver is ours it has to be nothing.
        const UINT places[READS] = {3, 250000, 500001, 999999, 4, saves ? 700000 : 3u, 640321, saves ? 100000 : 3u};
        const bool made[READS] = {true, true, true, true, false, false, true, false};
        for (int round = 0; round < 2; round++) {
            for (UINT i = 0; i < READS; i++) {
                if (!made[i] && i != 4) continue;
                D3D12_SHADER_RESOURCE_VIEW_DESC view{DXGI_FORMAT_UNKNOWN, D3D12_SRV_DIMENSION_BUFFER, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, {}};
                view.Buffer = {UINT64(i) * 10 + round, 1, 4, D3D12_BUFFER_SRV_FLAG_NONE};
                D3D12_CPU_DESCRIPTOR_HANDLE place = heap->GetCPUDescriptorHandleForHeapStart(), other = prepared->GetCPUDescriptorHandleForHeapStart();
                place.ptr += SIZE_T(places[i]) * step;
                other.ptr += SIZE_T(LIST - 1 - places[i]) * step;
                device->CreateShaderResourceView(made[i] ? numbers.Get() : nullptr, &view, round ? other : place);
                if (round) device->CopyDescriptorsSimple(1, place, other, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            }
            ID3D12DescriptorHeap* heaps[] = {heap.Get()};
            list->SetDescriptorHeaps(1, heaps);
            list->SetComputeRootSignature(root.Get());
            list->SetPipelineState(reading.Get());
            list->SetComputeRoot32BitConstants(0, READS, places, 0);
            list->SetComputeRootDescriptorTable(1, heap->GetGPUDescriptorHandleForHeapStart());
            list->SetComputeRootUnorderedAccessView(2, found->GetGPUVirtualAddress() + FAR_AWAY);
            list->Dispatch(READS, 1, 1);
            D3D12_RESOURCE_BARRIER barrier{};
            barrier.Transition = {found.Get(), 0, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE};
            list->ResourceBarrier(1, &barrier);
            list->CopyBufferRegion(readable.Get(), 0, found.Get(), FAR_AWAY, READS * 4);
            std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
            list->ResourceBarrier(1, &barrier);
            if (!check("read through the list", submit())) return;
            const UINT* results = reinterpret_cast<const UINT*>(seen);
            printf("through the list:");
            for (UINT i = 0; i < READS; i++) printf(" %u", results[i]);
            printf("\n");
            for (UINT i = 0; i < READS; i++)
                if (made[i] || i == 4 || saves) check("an entry of the list", results[i] == (made[i] ? 1000 + i * 10 + round : 0));
        }
        printf("a list of a million: takes %.0f MB empty, %.0f MB with a few entries\n", empty - before, used() - before);
        // Lists come and go. Each of these has at least 48 MB of its own.
        const double known = promised();
        for (int i = 0; i < 40; i++) {
            ComPtr<ID3D12DescriptorHeap> other;
            if (!check("one more list", device->CreateDescriptorHeap(&about, IID_PPV_ARGS(&other)))) return;
        }
        printf("after 40 more lists: %.0f MB more\n", promised() - known);
        check("lists that come and go", promised() - known < 512);
        printf("a list for the processor: takes %.0f MB\n", second);
        if (saves) check("a list given later", empty - before < 16 && second < 64);
    }

    // Memory that is given back has to come free, and new memory has to be empty again.
    void again() {
        const double before = used();
        const int known = bad;
        double slowest = 0, sum = 0;
        for (int round = 0; round < 20 && bad == known; round++) {
            ComPtr<ID3D12Resource> ours;
            UINT64* memory = nullptr;
            if (!check("a new buffer", buffer(SLICE, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE, ours)) ||
                !check("write to it", ours->Map(0, nullptr, reinterpret_cast<void**>(&memory)))) return;
            const UINT64 at = UINT64(round * 7 % 64) * MB / 8 + round;
            LARGE_INTEGER start, end, second;
            QueryPerformanceFrequency(&second);
            QueryPerformanceCounter(&start);
            memory[at] = mark(round);
            QueryPerformanceCounter(&end);
            const double took = double(end.QuadPart - start.QuadPart) * 1e6 / double(second.QuadPart);
            slowest = std::max(slowest, took), sum += took;
            if (!fetch(ours.Get(), 0, SLICE)) return;
            const UINT64* words = reinterpret_cast<const UINT64*>(seen);
            UINT64 others = 0;
            for (UINT64 i = 0; i < SLICE / 8; i += 512) others += i != at && words[i];
            check("a new buffer's contents", words[at] == mark(round) && !others);
        }
        printf("after 20 more buffers: %.0f MB more\n", used() - before);
        printf("the first touch: takes %.0f us, the slowest %.0f us\n", sum / 20, slowest);
        if (saves) check("all memory comes back", used() - before < 32);
    }
};

}  // namespace

int testLater(IDXGIAdapter1* adapter, bool onlyTouched) {
    Later later;
    later.onlyTouched = onlyTouched;
    later.go(adapter);
    printf("later=%s\n", bad ? "failed" : "ok");
    return bad;
}
