#include "Screen.hlsli"

StructuredBuffer<float4> bounds : register(t2);
Screen main(uint i : SV_VertexID, out nointerpolation float4 viewport : TEXCOORD1)
{
    Screen o;
    o.uv = float2(i == 1 ? 2 : 0, i == 2 ? -1 : 1);
    o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    viewport = bounds[0];
    return o;
}
