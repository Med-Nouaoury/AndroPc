// Plays a DirectX 12 game that loads textures for as long as Windows tells it that there is room, see "native.py test budget".
// Like real ones it counts only its textures, while everything that waits to be uploaded comes on top. On a phone all of that
// is the same memory, so our DirectX layer has to tell it of less until the whole stays within the limit.
// Words: MB of the limit, MB that come on top, MB of textures there are, seconds.
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <vector>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

int main(int count, char** words) {
    if (count < 5) return 2;
    const int limit = atoi(words[1]), extra = atoi(words[2]), all = atoi(words[3]), seconds = atoi(words[4]);
    constexpr int kPiece = 32;
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter1> first;
    ComPtr<IDXGIAdapter3> adapter;
    ComPtr<ID3D12Device> device;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))) || FAILED(factory->EnumAdapters1(0, &first)) || FAILED(first.As(&adapter)) ||
        FAILED(D3D12CreateDevice(first.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&device)))) return printf("no device\n"), 1;
    auto heap = [&](D3D12_HEAP_TYPE type, D3D12_HEAP_FLAGS flags) {
        D3D12_HEAP_DESC about{};
        about.SizeInBytes = UINT64(kPiece) << 20;
        about.Properties.Type = type;
        about.Flags = flags;
        ComPtr<ID3D12Heap> made;
        device->CreateHeap(&about, IID_PPV_ARGS(&made));
        return made;
    };
    auto ask = [&] {
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
        return info;
    };
    const UINT64 before = ask().CurrentUsage >> 20;
    std::vector<ComPtr<ID3D12Heap>> uploads, textures;
    for (int i = 0; i < extra / kPiece; i++) uploads.push_back(heap(D3D12_HEAP_TYPE_UPLOAD, D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS));
    int turns = 0, direction = 0, told = 0, taken = 0;
    for (int step = 0; step < seconds * 20; step++) {
        const DXGI_QUERY_VIDEO_MEMORY_INFO info = ask();
        told = int(info.Budget >> 20), taken = int((info.CurrentUsage >> 20) - before);
        const int own = int(textures.size()) * kPiece;
        const int now = own + kPiece <= std::min(told, all) ? 1 : own > told ? -1 : 0;
        if (now > 0) textures.push_back(heap(D3D12_HEAP_TYPE_DEFAULT, D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES));
        if (now < 0) {
            // As a real one would: first out of sight, and then away.
            ID3D12Pageable* last = textures.back().Get();
            device->Evict(1, &last);
            textures.pop_back();
        }
        if (now && now != direction) turns += direction != 0, direction = now;
        if (step % 40 == 0) printf("%2d s: told %d, textures %d, taken in all %d\n", step / 20, told, own, taken);
        Sleep(50);
    }
    const bool full = all >= limit;
    const bool good = taken <= limit + 128 && turns <= 4 && (full ? taken >= limit * 3 / 4 : told >= limit - 128 && int(textures.size()) * kPiece >= all - kPiece);
    printf("at the end: told %d, taken in all %d of %d, turned %d times\nresult=%s\n", told, taken, limit, turns, good ? "ok" : "failed");
    return good ? 0 : 1;
}
