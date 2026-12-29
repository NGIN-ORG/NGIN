#include "Frame.hlsli"
#define POST_VERTEX
#include "../../../Packages/NGIN.Renderer.PostProcessing/shaders/Display.hlsli"
StructuredBuffer<Camera> view : register(t0);
float4 main(uint id: SV_VertexID,out float2 uv:TEXCOORD0,out nointerpolation float aa:TEXCOORD1,
            out DisplayVaryings post): SV_Position
{
    post=ReadDisplay();
    aa=view[0].quality.x;
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    uv=xy*float2(.5,-.5)+.5;
    float4 rect=view[0].region;
    return float4(xy*rect.xy+rect.zw,0,1);
}
