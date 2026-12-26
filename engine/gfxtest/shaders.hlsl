// The kind of shaders games of 2008 use. Built into gfxtest.exe by build.bat.
float4 turn : register(c0);  // cosine, sine, height / width

struct Point { float4 place : POSITION; float4 color : COLOR0; float2 at : TEXCOORD0; };

Point vertex(float3 place : POSITION, float4 color : COLOR0, float2 at : TEXCOORD0) {
    Point p;
    float2 xy = float2(place.x * turn.x - place.y * turn.y, place.x * turn.y + place.y * turn.x);
    p.place = float4(xy.x * turn.z, xy.y, place.z, 1);
    p.color = color;
    p.at = at;
    return p;
}

sampler2D picture : register(s0);

float4 pixel(float4 color : COLOR0, float2 at : TEXCOORD0) : COLOR0 {
    return tex2D(picture, at) * color;
}
