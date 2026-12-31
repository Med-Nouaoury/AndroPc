// Built into gfxtest64.exe, see later.cpp. Takes one number from each of some buffers in a list of a million.
StructuredBuffer<uint> many[] : register(t0, space1);
RWStructuredBuffer<uint> found : register(u0);
cbuffer Places : register(b0) { uint4 places[2]; };

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) { found[id.x] = many[NonUniformResourceIndex(places[id.x / 4][id.x % 4])][0]; }
