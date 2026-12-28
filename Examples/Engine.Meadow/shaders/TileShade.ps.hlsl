Texture2D<float4> crownAtlas : register(t3);
SamplerState tiled : register(s4);
Texture2D<float4> oakLeaves : register(t5);
#include "TileMask.hlsli"

void main(float4 position : SV_Position, float2 uv : TEXCOORD0, nointerpolation float3 mask : TEXCOORD1)
{
    TileMask(position.xy,mask.xy);
    float2 dx=ddx(uv),dy=ddy(uv);
    if (mask.z==114) clip(crownAtlas.SampleGrad(tiled,uv,dx,dy).a-.43);
    if (mask.z==102) clip(leafAtlas.SampleGrad(tiled,uv,dx,dy).a-.43);
    if (mask.z==118) clip(oakLeaves.SampleGrad(tiled,uv,dx,dy).a-.43);
    if (mask.z==106) clip(bladeAtlas.SampleGrad(tiled,uv,dx,dy).a-.43);
}
