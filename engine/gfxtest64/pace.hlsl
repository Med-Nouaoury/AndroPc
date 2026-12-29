// Built into gfxtest64.exe by build.bat, for pace.cpp: small pieces of work like those of a large game's picture.
#if defined(PREPARE)  // the constants of all steps, one after the other
struct Told {
    float4x4 turns[6];
    float4 moves[8];
    uint4 which;
};
StructuredBuffer<Told> all : register(t1);
static Told told;
#define turn told.turns
#define move told.moves
#else
cbuffer Constants : register(b0) {
    float4x4 turn[6];
    float4 move[8];
    uint4 which;  // the number of this step or draw, and how many squares a side of the mesh has
};
#endif
SamplerState reader : register(s0);

// Only from constants, so it is the same for all pixels, and the driver moves it into the preamble.
float4 prepare() {
    float4x4 joined = turn[0];
    [unroll] for (uint i = 1; i < 6; i++) joined = mul(joined, turn[i]);
    float4 sum = 0;
    [unroll] for (uint n = 0; n < 8; n++) sum += mul(move[n], joined) / (1 + dot(move[n], move[n]));
    return sum;
}

#if defined(PREPARE)  // for GATHER: what is the same for all points of a step, for all steps
RWStructuredBuffer<float4> ready : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    told = all[id.x];
    ready[id.x] = prepare();
}
#elif defined(STEP)  // a small step, as games fill a room with fog: much to calculate, few points
Texture2D<float4> texels : register(t0);
RWStructuredBuffer<uint> found : register(u0);
#if defined(GATHER)  // all small steps in a single one. Every group finds out which of them it belongs to
StructuredBuffer<float4> ready : register(t1);
#endif

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID) {
#if defined(GATHER)
    const uint step = id.z / 8;
    id.z &= 7;
    const float4 same = ready[step];
#else
    const uint step = which.x;
    const float4 same = prepare();
#endif
    float4 v = texels.Load(uint3((id.xy + id.z * 5 + step) & 63, 0)) * 0.5 + saturate(same) * 0.5;
    [loop] for (uint i = 0; i < 40; i++) v = frac(v.yzwx * 1.37 + v * 0.61 + 0.013 * (id.z & 7));
    const uint4 n = uint4(v * 15 + 0.5);
    found[step * 10240 + id.z * 1280 + id.y * 40 + id.x] = n.x | n.y << 8 | n.z << 16 | n.w << 24;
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
#elif defined(MARK)  // a pixel that also writes down that it was drawn, as games do to find out which textures they need
RWStructuredBuffer<uint> found : register(u4);

float4 main(float4 at : SV_Position) : SV_Target0 {
    found[uint(at.y) * 1066 + uint(at.x)] = 7;
    return 0.5;
}
#elif defined(FILL)  // makes a large list without any order
RWStructuredBuffer<uint> values : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint n = id.y * 32768 + id.x;
    values[n] = (n ^ 0x5bd1e995) * 1664525 + (n >> 7) * 1013904223;
}
#else  // reads the large list and the large shadows. Each answer is where to look next, so the chip can only wait for it
Texture2D<float> shadows : register(t0);
StructuredBuffer<uint> values : register(t1);
RWStructuredBuffer<uint> found : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID) {
#if defined(NEAR)  // neighbours look in the same neighbourhood, as for light and shadows
    const uint start = ((group.y * 64 + group.x) * 1664525 + 1013904223) * 2654435769u, reach = 0xff;
#else
    const uint start = 0, reach = 0xffffffff;
#endif
    uint at = (id.y * 512 + id.x) * 2654435769u + 12345, sum = 0;
    [loop] for (uint i = 0; i < 12; i++) {
        const uint place = start + (at & reach);
        const uint value = values[(place * 61 + (at >> 24 & 7)) & 0x1ffffff];
        const float depth = shadows.Load(uint3((start >> 8) + (value & reach) & 8191, (start >> 19) + (value >> 13 & reach) & 4095, 0));
        sum += uint(depth * 4095 + 0.5);
        at = value ^ sum * 2654435769u;
    }
    found[id.y * 512 + id.x] = at ^ sum;
}
#endif
