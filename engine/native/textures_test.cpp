/* Tests d3d11.maxTextureSize, our own option in DXVK: textures without their largest levels.
 *
 * Every level of a texture has its own color, so what is drawn tells which level was read. Argument: the limit that the
 * layer was started with, or 0. Run by "python -I engine/native.py test". */
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>

template<typename T> struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com(Com&& other) : p(other.p) { other.p = nullptr; }
    Com& operator=(Com&& other) { std::swap(p, other.p); return *this; }
    ~Com() { if (p) p->Release(); }
    T* operator->() const { return p; }
    T** operator&() { return &p; }
};

static ID3D11Device* device;
static ID3D11DeviceContext* context;
static int failures;
static unsigned limit;

static void check(HRESULT result, const char* what) {
    if (SUCCEEDED(result)) return;
    printf("%s failed: %08lx\n", what, static_cast<unsigned long>(result));
    exit(2);
}

static void expect(bool right, const char* what, int found, int wanted) {
    if (!right) failures++;
    printf("%s  %s: %d%s", right ? "ok  " : "FAIL", what, found, right ? "\n" : "");
    if (!right) printf(", not %d\n", wanted);
}

/* A BC1 block of one color. Red counts the levels: level 3 is 3 * 16. */
static unsigned long long block(int level) {
    unsigned long long color = static_cast<unsigned long long>((level * 16 + 8) >> 3) << 11;
    return color | color << 16;
}

struct Level {
    std::vector<unsigned long long> blocks;
    D3D11_SUBRESOURCE_DATA data;
};

static std::vector<Level> levelsOf(unsigned size, unsigned count, int first = 0) {
    std::vector<Level> levels(count);
    for (unsigned i = 0; i < count; i++) {
        unsigned blocks = std::max(1u, ((size >> i) + 3) / 4);
        levels[i].blocks.assign(blocks * blocks, block(first + static_cast<int>(i)));
        levels[i].data = {levels[i].blocks.data(), blocks * 8, 0};
    }
    return levels;
}

static D3D11_TEXTURE2D_DESC describe(unsigned size, unsigned count, D3D11_USAGE usage) {
    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = desc.Height = size;
    desc.MipLevels = count;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_BC1_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = usage;
    desc.BindFlags = usage == D3D11_USAGE_STAGING ? 0 : D3D11_BIND_SHADER_RESOURCE;
    desc.CPUAccessFlags = usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_WRITE | D3D11_CPU_ACCESS_READ : 0;
    return desc;
}

static Com<ID3D11Texture2D> texture(const D3D11_TEXTURE2D_DESC& desc, const std::vector<Level>* levels) {
    std::vector<D3D11_SUBRESOURCE_DATA> data;
    if (levels) for (unsigned layer = 0; layer < desc.ArraySize; layer++) for (auto& level : *levels) data.push_back(level.data);
    Com<ID3D11Texture2D> made;
    check(device->CreateTexture2D(&desc, levels ? data.data() : nullptr, &made), "CreateTexture2D");
    return made;
}

static Com<ID3D11ComputeShader> shader(const char* text) {
    Com<ID3DBlob> code, errors;
    HRESULT result = D3DCompile(text, strlen(text), nullptr, nullptr, nullptr, "main", "cs_5_0", 0, 0, &code, &errors);
    if (errors.p) printf("%s\n", static_cast<const char*>(errors->GetBufferPointer()));
    check(result, "D3DCompile");
    Com<ID3D11ComputeShader> made;
    check(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &made), "CreateComputeShader");
    return made;
}

/* What a shader sees through a view: the level it reads when it draws the whole texture on this many pixels, and the size. */
static void look(ID3D11Texture2D* from, const D3D11_SHADER_RESOURCE_VIEW_DESC* desc, float pixels, float out[4]) {
    static Com<ID3D11ComputeShader> program = shader(
        "Texture2D<float4> image; SamplerState reader; RWStructuredBuffer<float4> found; cbuffer Size { float pixels; };"
        "[numthreads(1, 1, 1)] void main() { uint w, h, n; image.GetDimensions(0, w, h, n);"
        "  float4 color = image.SampleGrad(reader, float2(0.4, 0.4), float2(1 / pixels, 0), float2(0, 1 / pixels));"
        "  found[0] = float4(color.r * 255, w, n, color.a); }");
    Com<ID3D11ShaderResourceView> view;
    check(device->CreateShaderResourceView(from, desc, &view), "CreateShaderResourceView");

    static ID3D11Buffer *found, *copy, *size;
    static ID3D11UnorderedAccessView* target;
    static ID3D11SamplerState* reader;
    if (!found) {
        D3D11_BUFFER_DESC buffer = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16};
        check(device->CreateBuffer(&buffer, nullptr, &found), "CreateBuffer");
        check(device->CreateUnorderedAccessView(found, nullptr, &target), "CreateUnorderedAccessView");
        buffer = {16, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0, 0};
        check(device->CreateBuffer(&buffer, nullptr, &copy), "CreateBuffer");
        buffer = {16, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
        check(device->CreateBuffer(&buffer, nullptr, &size), "CreateBuffer");
        D3D11_SAMPLER_DESC sampler = {};
        sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sampler.MaxLOD = D3D11_FLOAT32_MAX;
        check(device->CreateSamplerState(&sampler, &reader), "CreateSamplerState");
    }
    float values[4] = {pixels};
    context->UpdateSubresource(size, 0, nullptr, values, 0, 0);
    context->CSSetShader(program.p, nullptr, 0);
    context->CSSetShaderResources(0, 1, &view.p);
    context->CSSetSamplers(0, 1, &reader);
    context->CSSetConstantBuffers(0, 1, &size);
    context->CSSetUnorderedAccessViews(0, 1, &target, nullptr);
    context->Dispatch(1, 1, 1);
    context->CopyResource(copy, found);
    D3D11_MAPPED_SUBRESOURCE map;
    check(context->Map(copy, 0, D3D11_MAP_READ, 0, &map), "Map");
    memcpy(out, map.pData, 16);
    context->Unmap(copy, 0);
    context->ClearState();
}

static int levelOf(float red) {
    return static_cast<int>(red + 0.5f) / 16;
}

/* Every level that a texture should still have has to show its own color. */
static void levels(const char* what, ID3D11Texture2D* from, unsigned size, int first = 0) {
    char text[160];
    for (unsigned pixels : {4096u, 2048u, 1024u, 512u, 256u, 64u}) {
        float seen[4];
        look(from, nullptr, static_cast<float>(pixels), seen);
        unsigned largest = limit ? std::min(size, limit) : size, read = std::min(largest, pixels);
        int wanted = first;
        for (unsigned s = size; s > read; s /= 2) wanted++;
        snprintf(text, sizeof(text), "%s, drawn on %u pixels, level", what, pixels);
        expect(levelOf(seen[0]) == wanted, text, levelOf(seen[0]), wanted);
    }
}

/* In MB: what the layer has taken for this program. */
static int taken() {
    Com<IDXGIDevice> dxgi;
    Com<IDXGIAdapter> adapter;
    Com<IDXGIAdapter3> newer;
    check(device->QueryInterface(IID_PPV_ARGS(&dxgi)), "IDXGIDevice");
    check(dxgi->GetAdapter(&adapter), "GetAdapter");
    check(adapter->QueryInterface(IID_PPV_ARGS(&newer)), "IDXGIAdapter3");
    DXGI_QUERY_VIDEO_MEMORY_INFO info;
    check(newer->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info), "QueryVideoMemoryInfo");
    return static_cast<int>(info.CurrentUsage >> 20);
}

/* A game that walks through its world: it keeps about 600 MB of textures and buffers of many sizes, and exchanges some of
 * them all the time. Tells how much more than that the layer takes, which on a phone nobody else can use. */
static void walk() {
    struct Kept { Com<ID3D11Texture2D> texture; Com<ID3D11Buffer> buffer; long long bytes; };
    static const unsigned sizes[] = {2048, 1024, 1024, 1024, 512, 512, 512, 512, 256, 256, 128, 64};
    std::vector<Kept> kept;
    unsigned seed = 1;
    auto random = [&seed](unsigned below) { return (seed = seed * 1103515245u + 12345u) / 65536u % below; };
    long long bytes = 0, most = 0, sum = 0;
    int without = taken(), rounds = 0;
    auto add = [&] {
        Kept one = {};
        if (random(4)) {
            unsigned size = sizes[random(12)], count = 1;
            for (unsigned side = size; side > 1; side /= 2) count++;
            one.texture = texture(describe(size, count, D3D11_USAGE_DEFAULT), nullptr);
            for (unsigned side = size; side; side /= 2) one.bytes += static_cast<long long>(std::max(side, 4u)) * std::max(side, 4u) / 2;
        } else {
            D3D11_BUFFER_DESC desc = {};
            desc.ByteWidth = (1 + random(random(8) ? 32 : 768)) * 16384;
            desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            desc.Usage = random(4) ? D3D11_USAGE_DEFAULT : D3D11_USAGE_DYNAMIC;
            desc.CPUAccessFlags = desc.Usage == D3D11_USAGE_DYNAMIC ? D3D11_CPU_ACCESS_WRITE : 0;
            check(device->CreateBuffer(&desc, nullptr, &one.buffer), "CreateBuffer");
            one.bytes = desc.ByteWidth;
        }
        bytes += one.bytes;
        kept.push_back(std::move(one));
    };
    for (int round = 0; round < 160; round++) {
        /* a new place now and then, where much goes at once */
        for (size_t n = kept.size() / (round % 40 == 39 ? 3 : 40); n; n--) {
            size_t at = random(static_cast<unsigned>(kept.size()));
            bytes -= kept[at].bytes;
            if (at + 1 < kept.size()) kept[at] = std::move(kept.back());
            kept.pop_back();
        }
        for (int n = 0; n < 60 && bytes < 600ll << 20; n++) add();
        context->Flush();
        Sleep(50);
        if (round < 40) continue;
        long long more = taken() - without - (bytes >> 20);
        sum += more;
        most = std::max(most, more);
        rounds++;
    }
    printf("while walking: %lld MB in use, %lld MB more taken on average, %lld at most\n", bytes >> 20, sum / rounds, most);
}

/* A game that writes large buffers anew for every picture. The layer must not ask for new memory each time. */
static void write() {
    static const unsigned sizes[] = {3, 5, 9, 12};
    Com<ID3D11Buffer> buffers[4], target;
    D3D11_BUFFER_DESC desc = {};
    desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    desc.ByteWidth = 65536;
    check(device->CreateBuffer(&desc, nullptr, &target), "CreateBuffer");
    desc.Usage = D3D11_USAGE_DYNAMIC;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    for (int i = 0; i < 4; i++) {
        desc.ByteWidth = sizes[i] << 20;
        check(device->CreateBuffer(&desc, nullptr, &buffers[i]), "CreateBuffer");
    }
    std::vector<double> times;
    LARGE_INTEGER before, after, second;
    QueryPerformanceFrequency(&second);
    for (int picture = 0; picture < 400; picture++) {
        QueryPerformanceCounter(&before);
        for (auto& buffer : buffers) {
            D3D11_MAPPED_SUBRESOURCE mapped;
            check(context->Map(buffer.p, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Map");
            memset(mapped.pData, picture, 65536);
            context->Unmap(buffer.p, 0);
            D3D11_BOX box = {0, 0, 0, 65536, 1, 1};
            context->CopySubresourceRegion(target.p, 0, 0, 0, 0, buffer.p, 0, &box);
        }
        context->Flush();
        QueryPerformanceCounter(&after);
        times.push_back(1000.0 * static_cast<double>(after.QuadPart - before.QuadPart) / static_cast<double>(second.QuadPart));
        Sleep(5);
    }
    std::sort(times.begin() + 100, times.end());
    printf("while writing: %.2f ms for a picture, %.2f for the slowest of a hundred\n", times[250], times[397]);
}

int wmain(int count, wchar_t** arguments) {
    limit = count > 1 ? static_cast<unsigned>(_wtoi(arguments[1])) : 0;
    D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context), "D3D11CreateDevice");

    if (count > 2) return arguments[2][1] == L'a' ? walk() : write(), 0;

    auto data = levelsOf(4096, 13);
    auto smaller = levelsOf(1024, 11);

    /* made with their contents */
    auto kept = texture(describe(4096, 13, D3D11_USAGE_IMMUTABLE), &data);
    levels("made at once", kept.p, 4096);

    /* the game is not told */
    D3D11_TEXTURE2D_DESC told;
    kept->GetDesc(&told);
    expect(told.Width == 4096 && told.MipLevels == 13, "size that the game is told", static_cast<int>(told.Width), 4096);

    /* filled level by level */
    auto filled = texture(describe(4096, 13, D3D11_USAGE_DEFAULT), nullptr);
    for (unsigned i = 0; i < 13; i++) context->UpdateSubresource(filled.p, i, nullptr, data[i].blocks.data(), data[i].data.SysMemPitch, 0);
    levels("filled level by level", filled.p, 4096);

    /* a part of a level only */
    D3D11_BOX box = {0, 0, 0, 256, 512, 1};
    auto red = levelsOf(512, 1, 9);
    context->UpdateSubresource(filled.p, 3, &box, red[0].blocks.data(), red[0].data.SysMemPitch, 0);
    float seen[4];
    look(filled.p, nullptr, 512, seen);
    expect(levelOf(seen[0]) == 9, "a part of level 3 has new contents", levelOf(seen[0]), 9);

    /* from memory that the game can write, as a whole and by levels */
    auto staging = texture(describe(4096, 13, D3D11_USAGE_STAGING), &data);
    auto whole = texture(describe(4096, 13, D3D11_USAGE_DEFAULT), nullptr);
    context->CopyResource(whole.p, staging.p);
    levels("copied from memory as a whole", whole.p, 4096);
    auto parts = texture(describe(4096, 13, D3D11_USAGE_DEFAULT), nullptr);
    for (unsigned i = 0; i < 13; i++) context->CopySubresourceRegion(parts.p, i, 0, 0, 0, staging.p, i, nullptr);
    levels("copied from memory by levels", parts.p, 4096);

    /* between two textures, as a whole */
    auto twin = texture(describe(4096, 13, D3D11_USAGE_DEFAULT), nullptr);
    context->CopyResource(twin.p, kept.p);
    levels("copied from another texture", twin.p, 4096);

    /* the way games load more detail: a larger texture takes over what the smaller one has */
    auto low = levelsOf(1024, 11, 2);
    auto before = texture(describe(1024, 11, D3D11_USAGE_IMMUTABLE), &low);
    auto after = texture(describe(4096, 13, D3D11_USAGE_DEFAULT), nullptr);
    context->UpdateSubresource(after.p, 0, nullptr, data[0].blocks.data(), data[0].data.SysMemPitch, 0);
    context->UpdateSubresource(after.p, 1, nullptr, data[1].blocks.data(), data[1].data.SysMemPitch, 0);
    for (unsigned i = 0; i < 11; i++) context->CopySubresourceRegion(after.p, i + 2, 0, 0, 0, before.p, i, nullptr);
    levels("more detail loaded", after.p, 4096);

    /* and less: a smaller one takes over the small levels */
    auto less = texture(describe(1024, 11, D3D11_USAGE_DEFAULT), nullptr);
    for (unsigned i = 0; i < 11; i++) context->CopySubresourceRegion(less.p, i, 0, 0, 0, kept.p, i + 2, nullptr);
    levels("detail given back", less.p, 1024, 2);

    /* views of some levels */
    D3D11_SHADER_RESOURCE_VIEW_DESC view = {};
    view.Format = DXGI_FORMAT_BC1_UNORM;
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    for (unsigned most = 0; most < 6; most++) for (unsigned number : {1u, 2u, 0xffffffffu}) {
        view.Texture2D = {most, number};
        look(kept.p, &view, 8192, seen);
        int least = 0;
        for (unsigned s = 4096; limit && s > limit; s /= 2) least++;
        char text[80];
        snprintf(text, sizeof(text), "a view from level %u, %d of them, shows", most, static_cast<int>(number));
        expect(levelOf(seen[0]) == std::max(least, static_cast<int>(most)), text, levelOf(seen[0]), std::max(least, static_cast<int>(most)));
        look(kept.p, &view, 1, seen);
        int last = number == 0xffffffffu ? 12 : std::max(least, static_cast<int>(most + number) - 1);
        expect(levelOf(seen[0]) == last, "  and at its small end", levelOf(seen[0]), last);
    }

    /* what must stay whole: textures with one level, tables, and those that the game draws */
    auto single = levelsOf(4096, 1, 5);
    auto one = texture(describe(4096, 1, D3D11_USAGE_IMMUTABLE), &single);
    look(one.p, nullptr, 4096, seen);
    expect(levelOf(seen[0]) == 5 && seen[1] == 4096, "a texture with one level keeps its size", static_cast<int>(seen[1]), 4096);
    auto drawn = describe(4096, 13, D3D11_USAGE_DEFAULT);
    drawn.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    auto table = texture(drawn, nullptr);
    look(table.p, nullptr, 4096, seen);
    expect(seen[1] == 4096, "a table keeps its size", static_cast<int>(seen[1]), 4096);
    drawn.BindFlags |= D3D11_BIND_RENDER_TARGET;
    auto target = texture(drawn, nullptr);
    look(target.p, nullptr, 4096, seen);
    expect(seen[1] == 4096, "a picture that the game draws keeps its size", static_cast<int>(seen[1]), 4096);
    look(kept.p, nullptr, 4096, seen);
    expect(seen[1] == (limit ? limit : 4096), "size of the largest level that a shader is told", static_cast<int>(seen[1]), static_cast<int>(limit ? limit : 4096));

    /* sides of different length, and layers */
    auto wide = describe(4096, 13, D3D11_USAGE_IMMUTABLE);
    wide.Height = 1024;
    wide.ArraySize = 3;
    std::vector<Level> flat(13);
    for (unsigned i = 0; i < 13; i++) {
        unsigned across = std::max(1u, ((4096u >> i) + 3) / 4), down = std::max(1u, ((1024u >> i) + 3) / 4);
        flat[i].blocks.assign(across * down, block(static_cast<int>(i)));
        flat[i].data = {flat[i].blocks.data(), across * 8, 0};
    }
    auto layers = texture(wide, &flat);
    view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    view.Texture2D = {0, 0xffffffffu};
    look(layers.p, &view, 256, seen);
    expect(levelOf(seen[0]) == 4, "a wide texture with layers, drawn on 256 pixels, level", levelOf(seen[0]), 4);

    /* recorded on another thread's list */
    Com<ID3D11DeviceContext> later;
    check(device->CreateDeferredContext(0, &later), "CreateDeferredContext");
    auto recorded = texture(describe(4096, 13, D3D11_USAGE_DEFAULT), nullptr);
    for (unsigned i = 0; i < 13; i++) later->UpdateSubresource(recorded.p, i, nullptr, data[i].blocks.data(), data[i].data.SysMemPitch, 0);
    Com<ID3D11CommandList> list;
    check(later->FinishCommandList(FALSE, &list), "FinishCommandList");
    context->ExecuteCommandList(list.p, FALSE);
    levels("filled by a recorded list", recorded.p, 4096);

    /* and what it is for: 300 textures of 2048 pixels take 800 MB */
    auto usual = levelsOf(2048, 12);
    std::vector<Com<ID3D11Texture2D>> many;
    int without = taken();
    for (int i = 0; i < 300; i++) {
        many.push_back(texture(describe(2048, 12, D3D11_USAGE_IMMUTABLE), &usual));
        if (i % 25 == 24) context->Flush();
    }
    look(many[299].p, nullptr, 512, seen);
    int took = taken() - without, most = limit == 0 ? 1100 : limit == 1024 ? 330 : 180;
    expect(took <= most && (limit || took >= 750), "300 textures of 2048 pixels take this many MB", took, most);

    printf("%s: %d wrong\n", failures ? "FAILED" : "PASSED", failures);
    return failures ? 1 : 0;
}
