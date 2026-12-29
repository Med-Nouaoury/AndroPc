// Built into gfxtest64.exe by build.bat, for early.cpp: small steps and small draws that work out much from their constants
// first, as a game's do. With SAMPLED they read the texture through a sampler, otherwise directly: the same texels.
cbuffer Constants : register(b0) {
    float4x4 turn[6];
    float4 move[8];
    uint4 which;  // the number of this step or draw
};
Texture2D<float4> texels : register(t0);
SamplerState reader : register(s0);

// Only from constants, so it is the same for all pixels, and the driver moves it into the preamble.
float4 prepare() {
    float4x4 all = turn[0];
    [unroll] for (uint i = 1; i < 6; i++) all = mul(all, turn[i]);
    float4 sum = 0;
    [unroll] for (uint n = 0; n < 8; n++) sum += mul(move[n], all) / (1 + dot(move[n], move[n]));
    return sum;
}

float4 value(uint2 at) {
    at &= 63;
#ifdef SAMPLED
    float4 texel = texels.SampleLevel(reader, (at + 0.5) / 64, 0);
#else
    float4 texel = texels.Load(uint3(at, 0));
#endif
    return texel * 0.5 + saturate(prepare()) * 0.5;
}

#ifdef STEP
RWStructuredBuffer<uint> found : register(u0);

[numthreads(4, 4, 4)]
void main(uint3 id : SV_DispatchThreadID) {
    uint4 v = uint4(value(id.xy + id.z * 5 + which.x) * 255 + 0.5);
    found[(which.x % 64) * 1024 + id.z * 256 + id.y * 16 + id.x] = v.x | v.y << 8 | v.z << 16 | v.w << 24;
}
#elif defined(CORNERS)
float4 main(uint n : SV_VertexID) : SV_Position {
    // Squares of 8 pixels, 64 in a row
    float2 corner = float2(n & 1, n >> 1) + float2(which.x % 64, which.x / 64 % 64);
    return float4(corner.x / 32 - 1, 1 - corner.y / 32, 0.5, 1);
}
#else
float4 main(float4 at : SV_Position) : SV_Target { return value(uint2(at.xy) + which.x); }
#endif
