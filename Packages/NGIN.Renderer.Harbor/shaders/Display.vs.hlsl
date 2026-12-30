#include "Camera.hlsli"
StructuredBuffer<Camera> view : register(t3);

struct Pixel
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float2 origin : TEXCOORD1;
};

Pixel main(uint id : SV_VertexID)
{
    Pixel o;
    o.position = float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1);
    o.uv = o.position.xy * float2(0.5, -0.5) + 0.5;
    o.origin = view[0].viewport.xy;
    return o;
}
