#include "Bloom.hlsli"
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0):SV_Target0
{
    uint w,h;
    source.GetDimensions(w,h);
    float2 s=1.0/float2(w,h);
    float3 sum=Read(uv-s)+Read(uv+s)+Read(uv+float2(-s.x,s.y))+Read(uv+float2(s.x,-s.y));
    return float4(max(sum*.25-.746,0),1);
}
