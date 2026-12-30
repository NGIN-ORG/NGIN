#include "Frame.hlsli"
StructuredBuffer<Camera> view : register(t0);
float4 main(uint id : SV_VertexID,out float2 uv:TEXCOORD0,out float3 ray:TEXCOORD1,
            out nointerpolation float4 eye:TEXCOORD2,out nointerpolation float4 fwd:TEXCOORD3,
            out nointerpolation float4 right:TEXCOORD4,out nointerpolation float4 up:TEXCOORD5, out nointerpolation float lift:TEXCOORD6,
            out nointerpolation float gtao:TEXCOORD7,out nointerpolation float4 divider:TEXCOORD8) : SV_Position
{
    Camera c=view[0];
    float2 xy=float2(id==1?3:-1,id==2?3:-1);
    uv=xy*float2(.5,-.5)+.5;
    ray=Ray(uv,c);
    lift=c.upDoor.w;
    gtao=c.target.z;
    divider=c.partition;
    eye=float4(c.eyeTime.xyz,c.features.z);
    fwd=c.forwardTan;
    right=c.rightAspect;
    up=float4(c.upDoor.xyz,c.features.w);
    return float4(xy,0,1);
}
