#include "Mist.hlsli"
Texture2D<float> depth : register(t1);

float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
            nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 fwd:TEXCOORD3,
            nointerpolation float4 right:TEXCOORD4,nointerpolation float4 up:TEXCOORD5,nointerpolation float lift:TEXCOORD6,
            nointerpolation float gtao:TEXCOORD7,nointerpolation float4 divider:TEXCOORD8) : SV_Target0
{
    partitionPlane=divider;
    if(!eye.w) return 0;
    uint w,h;
    depth.GetDimensions(w,h);
    float end=min(12,.035*length(ray)/max(.0001,depth.Load(int3(uv*float2(w,h),0))));
    return IntegrateMist(eye.xyz,normalize(ray),end,lift);
}
