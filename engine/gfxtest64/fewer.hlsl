// Built into gfxtest64.exe, see fewer.cpp. Compares every block of one level of a picture with what belongs there.
Texture2DArray<float4> picture : register(t0);
RWStructuredBuffer<uint> found : register(u0);
cbuffer What : register(b0) {
    uint slot;    // where the results go
    uint kind;    // 0: BC1 or BC3, 1: BC5, 2: RGBA8
    uint seed;
    uint level;   // of the view
    uint longer;  // the longer side of the whole picture, by which a level tells its number
};

uint mark(uint number, uint layer, uint2 block) {
    uint word = seed * 0x9e3779b1u ^ number * 0x85ebca77u ^ layer * 0xc2b2ae3du ^ block.x * 0x27d4eb2fu ^ block.y * 0x165667b1u;
    word ^= word >> 15;
    word *= 0x2c1b3c6du;
    word ^= word >> 12;
    return word & 0xffffu;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint width, height, layers, levels;
    picture.GetDimensions(level, width, height, layers, levels);
    const uint side = kind == 2 ? 1 : 4, number = firstbithigh(longer) - firstbithigh(max(width, height));
    const uint2 blocks = (uint2(width, height) + side - 1) / side;
    if (!any(id)) found[slot * 4 + 2] = number, found[slot * 4 + 3] = levels;
    if (any(id.xy >= blocks) || id.z >= layers) return;
    // Another place in every block.
    const uint2 inside = min(id.xy * side + (id.yx % side), uint2(width, height) - 1);
    const float4 color = picture.Load(int4(inside, id.z, level));
    const uint code = kind == 0 ? uint(round(color.r * 31)) << 11 | uint(round(color.g * 63)) << 5 | uint(round(color.b * 31))
                                : uint(round(color.r * 255)) | uint(round(color.g * 255)) << 8;
    InterlockedAdd(found[slot * 4 + (code == mark(number, id.z, id.xy) ? 0 : 1)], 1);
}
