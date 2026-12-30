#include "Bloom.hlsli"
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0):SV_Target0
{
    return Blur(uv,float2(0,1));
}
