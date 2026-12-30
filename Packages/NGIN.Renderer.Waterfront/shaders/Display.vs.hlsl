#include "Frame.hlsli"
#define POST_VERTEX
#include "../../NGIN.Renderer.PostProcessing/shaders/Display.hlsli"
StructuredBuffer<Camera> view : register(t0);
float4 main(uint id: SV_VertexID,out float3 sampleAt:TEXCOORD0,out DisplayVaryings post,
            out nointerpolation float4 viewport:TEXCOORD1): SV_Position
{
    post=ReadDisplay();
    viewport=view[0].viewport;
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    sampleAt=float3(xy*float2(.5,-.5)+.5,view[0].lampExposure.w);
    return float4(xy,0,1);
}
