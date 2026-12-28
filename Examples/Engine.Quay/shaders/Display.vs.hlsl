#include "Frame.hlsli"
StructuredBuffer<Camera> view : register(t0);
float4 main(uint id: SV_VertexID,out float3 sampleAt:TEXCOORD0): SV_Position
{
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    sampleAt=float3(xy*float2(.5,-.5)+.5,view[0].lampExposure.w);
    return float4(xy,0,1);
}
