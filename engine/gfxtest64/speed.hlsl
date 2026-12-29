// Built into gfxtest64.exe by build.bat, for textures.cpp: reads many small textures, as a game's materials do.
Texture2DArray<float4> small[32] : register(t0);
SamplerState reader : register(s0);
RWStructuredBuffer<uint> out0 : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    float4 sum = 0;
    // A little more than one texel to the next pixel, and between two levels
    [unroll] for (uint n = 0; n < 32; n++) sum += small[n].SampleLevel(reader, float3((id.xy + n * 7.3) * (1.3 / 64), 0), 0.4);
    if (sum.x + sum.y + sum.z + sum.w < 0) out0[0] = 1;  // never, but the compiler cannot know
}
