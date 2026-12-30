float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0, nointerpolation uint2 masks : TEXCOORD1,
            nointerpolation float4 color : TEXCOORD2) : SV_Target0
{
    uint2 at = min(uint2(uv*float2(5,7)), uint2(4,6));
    uint bit = at.x*7 + at.y;
    uint mask = bit >= 28 ? masks.y : masks.x;
    return ((mask >> (bit % 28)) & 1) ? color : 0;
}
