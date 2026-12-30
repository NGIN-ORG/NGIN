#include "Camera.hlsli"
StructuredBuffer<Camera> view : register(t0);

struct Sky
{
    float4 position : SV_Position;
    float3 ray : TEXCOORD0;
    nointerpolation float4 sunTime : TEXCOORD1;
    nointerpolation float seconds : TEXCOORD2;
};

Sky main(uint id : SV_VertexID)
{
    float2 xy = float2(id == 1 ? 3 : -1, id == 2 ? 3 : -1);
    Camera cam = view[0];
    Sky o;
    o.position = float4(xy, 0, 1);
    xy -= cam.temporal.xy;
    o.ray = cam.forwardTan.xyz + cam.forwardTan.w * (cam.upGroups.xyz * xy.y + cam.rightAspect.xyz * xy.x * cam.rightAspect.w);
    o.sunTime = float4(cam.sunShadow.xyz, cam.viewport.z);
    o.seconds = cam.eyeTime.w;
    return o;
}
