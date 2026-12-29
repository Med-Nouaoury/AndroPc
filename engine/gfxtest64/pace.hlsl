// Built into gfxtest64.exe by build.bat, for pace.cpp: small pieces of work like those of a large game's picture.
cbuffer Constants : register(b0) {
    float4x4 turn[6];
    float4 move[8];
    uint4 which;  // the number of this step or draw, and how many squares a side of the mesh has
};
SamplerState reader : register(s0);

// Only from constants, so it is the same for all pixels, and the driver moves it into the preamble.
float4 prepare() {
    float4x4 all = turn[0];
    [unroll] for (uint i = 1; i < 6; i++) all = mul(all, turn[i]);
    float4 sum = 0;
    [unroll] for (uint n = 0; n < 8; n++) sum += mul(move[n], all) / (1 + dot(move[n], move[n]));
    return sum;
}

#if defined(STEP)  // a small step, as games fill a room with fog: much to calculate, few points
Texture2D<float4> texels : register(t0);
RWStructuredBuffer<uint> found : register(u0);

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID) {
    float4 v = texels.Load(uint3((id.xy + id.z * 5 + which.x) & 63, 0)) * 0.5 + saturate(prepare()) * 0.5;
    [loop] for (uint i = 0; i < 40; i++) v = frac(v.yzwx * 1.37 + v * 0.61 + 0.013 * (id.z & 7));
    const uint4 n = uint4(v * 15 + 0.5);
    found[(which.x % 64) * 10240 + (id.z * 1280 + id.y * 40 + id.x) % 10240] = n.x | n.y << 8 | n.z << 16 | n.w << 24;
}
#elif defined(FOG)  // a step with much in hand at once, and that knows its group: a wrong place anywhere changes the result
Texture2D<float4> texels : register(t0);
RWStructuredBuffer<uint> found : register(u0);

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID, uint3 inside : SV_GroupThreadID, uint3 group : SV_GroupID, uint number : SV_GroupIndex) {
    const float4 start = saturate(prepare()) * 0.25;
    float4 v[7];
    [unroll] for (uint k = 0; k < 7; k++) v[k] = texels.Load(uint3((id.xy + inside.yz * k + group.xz * 3 + id.z + which.x) & 63, 0)) * 0.75 + start;
    [loop] for (uint i = 0; i < 24; i++) {
        const float4 first = v[0];
        [unroll] for (uint n = 0; n < 6; n++) v[n] = frac(v[n + 1].yzwx * 1.37 + v[n] * 0.61 + 0.013 * (number & 7));
        v[6] = frac(first.wxyz * 1.21 + v[6] * 0.53 + 0.017 * (group.x & 7));
        // Now and then something from far away, as light in fog is looked up
        if (i % 8 == 7) v[i / 8] = lerp(v[i / 8], texels.Load(uint3(uint2(v[3].xy * 255 + 0.5) & 63, 0)), 0.5);
    }
    float4 sum = 0;
    [unroll] for (uint m = 0; m < 7; m++) sum += v[m] * (m + 1) / 28;
    const uint4 n = uint4(sum * 15 + 0.5);
    found[(which.x % 64) * 10240 + (id.z * 1280 + id.y * 40 + id.x) % 10240] = n.x | n.y << 4 | n.z << 8 | n.w << 12 | number << 16 | (group.x * 7 + group.y * 3 + group.z) << 24;
}
#elif defined(PICTURE)  // reads a large picture all over
Texture2D<float4> texels : register(t0);
RWStructuredBuffer<uint> found : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    float4 sum = 0;
    [loop] for (uint i = 0; i < 12; i++) sum += texels.SampleLevel(reader, frac(float2(id.xy) * 0.0039 + float2(i * 0.171, i * 0.377)), 0);
    found[id.y * 512 + id.x] = uint(sum.x * 1000 + 0.5) + uint(sum.y * 1000 + 0.5) * 65536;
}
#elif defined(ROOM)  // one room of values into another
Texture3D<float4> from : register(t0);
RWTexture3D<float4> into : register(u0);

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID) {
    float4 sum = from[id] * 2;
    sum += from[uint3(id.x ^ 1, id.yz)] + from[uint3(id.x, id.y ^ 1, id.z)] + from[uint3(id.xy, id.z ^ 1)];
    into[id] = sum * 0.2 + float4(id.x & 1, id.y & 1, id.z & 1, 1) * 0.001;
}
#elif defined(MESH)  // vertices from a buffer
struct Corner { float3 at : POSITION; float2 where : TEXCOORD; };

float4 main(Corner corner, out float2 where : TEXCOORD) : SV_Position {
    where = corner.where;
    return float4(corner.at.xy * 0.96 + 0.0005 * float2(which.x % 7, which.x % 5), corner.at.z + 0.001 * which.x, 1);
}
#elif defined(LAYERS)  // the first pictures of a game: four at once, all values large
Texture2D<float4> texels : register(t0);
struct Out { float4 a : SV_Target0, b : SV_Target1, c : SV_Target2, d : SV_Target3; };

Out main(float4 at : SV_Position, float2 where : TEXCOORD) {
    Out result;
    const float4 texel = texels.Sample(reader, where * 4);
    result.a = texel;
    result.b = texel.wzyx * 0.5;
    result.c = float4(where, at.z, 1);
    result.d = float4(which.x / 32.0, texel.xy, 1);
    return result;
}
#elif defined(CORNERS)  // squares of 8 pixels, 64 in a row
float4 main(uint n : SV_VertexID) : SV_Position {
    const float2 corner = float2(n & 1, n >> 1) + float2(which.x % 64, which.x / 64 % 64);
    return float4(corner.x / 32 - 1, 1 - corner.y / 32, 0.5, 1);
}
#else  // a small thing, with a texture of its own
Texture2D<float4> texels : register(t0);
Texture2D<float4> others : register(t1);

float4 main(float4 at : SV_Position) : SV_Target {
    const uint2 place = uint2(at.xy) + which.x & 63;
    return texels.Load(uint3(place, 0)) * 0.4 + others.Load(uint3(place.yx, 0)) * 0.3 + saturate(prepare()) * 0.3;
}
#endif
