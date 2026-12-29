#include "Daylight.hlsli"
#define POST_VERTEX
#include "../../../Packages/NGIN.Renderer.PostProcessing/shaders/Display.hlsli"

StructuredBuffer<Camera> view : register(t0);
struct Resolve
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float4 sizeDebug : TEXCOORD1;
    nointerpolation float4 eyeScale : TEXCOORD2;
    float3 ray : TEXCOORD3;
    Climate climate;
    DisplayVaryings post;
};

Resolve main(uint id : SV_VertexID)
{
    Camera c = view[0];
    float2 xy = float2(id == 1 ? 3 : -1, id == 2 ? 3 : -1);
    Resolve o;
    o.position = float4(xy * c.region.xy + c.region.zw, 0,1);
    o.uv = xy * float2(0.5,-0.5) + 0.5;
    o.sizeDebug = float4(c.resolution.xy,c.forwardTan.w,c.upDebug.w);
    o.eyeScale = float4(c.eyeTime.xyz,c.resolution.z);
    o.ray = c.forwardTan.xyz + c.forwardTan.w * (c.upDebug.xyz * xy.y + c.rightAspect.xyz * xy.x * c.rightAspect.w);
    o.climate = ToClimate(c);
    o.post = ReadDisplay();
    return o;
}
