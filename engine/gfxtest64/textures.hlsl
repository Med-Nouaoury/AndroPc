// Built into gfxtest64.exe by build.bat, for textures.cpp: counts where a texture differs from the same one in an array.
#if CUBE
TextureCube<float4> one : register(t0);
TextureCubeArray<float4> many : register(t1);
#elif LAYERS
Texture2DArray<float4> one : register(t0);
Texture2DArray<float4> many : register(t1);
#else
Texture2D<float4> one : register(t0);
Texture2DArray<float4> many : register(t1);
#endif
SamplerState reader : register(s0);
RWStructuredBuffer<uint> wrong : register(u0);
cbuffer About : register(b0) { uint width, height, levels, layers, first, slot; float margin; };

void compare(float4 a, float4 b, float allowed, uint at) {
    // The larger the number, the more its last digits may differ, because the chip mixes neighbors with a few bits only.
    if (any(abs(a - b) > allowed * max(1, abs(b)))) InterlockedAdd(wrong[slot * 2 + at], 1);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (id.x >= width || id.y >= height || id.z >= layers) return;
#if CUBE
    float2 on = (float2(id.xy) + 0.5) / width * 2 - 1;
    const float3 ways[6] = {float3(1, -on.y, -on.x), float3(-1, -on.y, on.x), float3(on.x, 1, on.y), float3(on.x, -1, -on.y), float3(on.x, -on.y, 1), float3(-on.x, -on.y, -1)};
    for (uint n = 0; n < levels * 2; n++) compare(one.SampleLevel(reader, ways[id.z], n * 0.5), many.SampleLevel(reader, float4(ways[id.z], 0), n * 0.5), margin, 1);
#else
    for (uint level = 0; level < levels; level++) {
        uint2 size = max(uint2(width, height) >> level, 1);
        if (any(id.xy >= size)) break;
#if LAYERS
        float4 a = one.Load(int4(id.xy, id.z, level));
#else
        float4 a = one.Load(int3(id.xy, level));
#endif
        compare(a, many.Load(int4(id.xy, first + id.z, level)), 0, 0);
        // Between texels and between levels, and beyond the edge, where it begins again.
        float2 at = (float2(id.xy) * 1.25 + 0.4) / size;
        float between = level + 0.375;
        float4 c = many.SampleLevel(reader, float3(at, first + id.z), between);
#if LAYERS
        compare(one.SampleLevel(reader, float3(at, id.z), between), c, margin, 1);
#else
        compare(one.SampleLevel(reader, at, between), c, margin, 1);
#endif
    }
#endif
}
