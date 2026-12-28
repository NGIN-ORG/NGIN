#include "Daylight.hlsli"

StructuredBuffer<Camera> view : register(t0);
struct Sky
{
    float4 position : SV_Position;
    float3 ray : TEXCOORD0;
    nointerpolation float seconds : TEXCOORD1;
    Climate climate;
};

Sky main(uint id : SV_VertexID)
{
    float2 xy = float2(id == 1 ? 3 : -1, id == 2 ? 3 : -1);
    Camera c = view[0];
    Sky o;
    o.position = float4(xy,0,1);
    o.ray = c.forwardTan.xyz + c.forwardTan.w * (c.upDebug.xyz * xy.y + c.rightAspect.xyz * xy.x * c.rightAspect.w);
    o.seconds = c.eyeTime.w;
    o.climate = ToClimate(c);
    return o;
}
