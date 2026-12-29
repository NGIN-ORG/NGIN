#include "Partition.hlsli"
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/Lighting.hlsli"
Texture2D<float> depth : register(t1);
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
            nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 fwd:TEXCOORD3,
            nointerpolation float4 right:TEXCOORD4,nointerpolation float4 up:TEXCOORD5,nointerpolation float lift:TEXCOORD6) : SV_Target0
{
    opening=lift;
    if(!eye.w) return float4(0,0,0,1);
    uint w,h;
    depth.GetDimensions(w,h);
    float z=min(12,.035/max(.001,depth.Load(int3(uv*float2(w,h),0))));
    float3 d=normalize(ray);
    float stepLength=z*length(ray)/12;
    float3 light=0;
    [loop] for(int i=0;i<12;i++)
    {
        float3 p=eye.xyz+d*((i+.5)*stepLength);
        light+=FogScattering(p,-d);
    }
    return float4(light*.007*stepLength,exp(-.014*z));
}
