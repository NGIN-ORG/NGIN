#include "Screen.hlsli"

Screen main(uint i : SV_VertexID)
{
    Screen o;
    o.uv = float2(i == 1 ? 2 : 0, i == 2 ? -1 : 1);
    o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
