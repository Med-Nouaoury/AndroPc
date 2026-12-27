// Built into gfxtest64.exe by build.bat: once for DirectX 11 and once, with the newer compiler, for DirectX 12.
cbuffer Turn : register(b0) { float4 turn; };  // cosine, sine, height / width

struct Point { float4 place : SV_Position; float4 color : COLOR0; float2 at : TEXCOORD0; };

Point vertex(float3 place : POSITION, float4 color : COLOR0, float2 at : TEXCOORD0) {
    Point p;
    float2 xy = float2(place.x * turn.x - place.y * turn.y, place.x * turn.y + place.y * turn.x);
    p.place = float4(xy.x * turn.z, xy.y, place.z, 1);
    p.color = color;
    p.at = at;
    return p;
}

Texture2D picture : register(t0);
SamplerState smooth : register(s0);

float4 pixel(Point p) : SV_Target { return picture.Sample(smooth, p.at) * p.color; }

// Games also use the graphics chip to calculate.
RWStructuredBuffer<uint> numbers : register(u0);

[numthreads(64, 1, 1)]
void compute(uint3 id : SV_DispatchThreadID) { numbers[id.x] = id.x * id.x + 7; }
