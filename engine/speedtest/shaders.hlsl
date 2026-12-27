// Built into speedtest.exe by build.bat.
cbuffer Part : register(b0) { float4 part; };  // place x, y, size, brightness

struct Point { float4 place : SV_Position; float2 at : TEXCOORD0; };

// Two triangles without a vertex buffer.
Point vertex(uint number : SV_VertexID) {
    Point p;
    p.at = float2(number & 1, number >> 1);
    p.place = float4(part.xy + (p.at * 2 - 1) * part.z, 0.5, 1);
    return p;
}

Texture2D picture : register(t0);
SamplerState smooth : register(s0);

float4 simple(Point p) : SV_Target { return picture.Sample(smooth, p.at) * part.w; }

// About as much work for each pixel as one light in a newer game: some reads from pictures, and math.
float4 costly(Point p) : SV_Target {
    float3 sum = 0;
    for (int i = 0; i < 8; i++) {
        float3 c = picture.Sample(smooth, p.at * (i + 1) + part.xy).rgb;
        float3 n = normalize(c * 2 - 0.9);
        sum += c * pow(saturate(dot(n, normalize(float3(p.at, 1)))), 8 + i) + sqrt(c + 0.01) * 0.1;
    }
    return float4(sum * part.w, 1);
}
