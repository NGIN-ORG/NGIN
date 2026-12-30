#include "Camera.hlsli"
#include "Water.hlsli"

StructuredBuffer<Camera> view : register(t0);

RiverPixel main(uint id : SV_VertexID)
{
    RiverPixel o;
    Camera cam = view[0];
    float2 xy = float2(id == 1 ? 3 : -1, id == 2 ? 3 : -1);
    o.position = float4(xy,0,1);
    o.right = float4(cam.rightAspect.xyz, cam.forwardTan.w * cam.rightAspect.w);
    o.up = float4(cam.upGroups.xyz,cam.forwardTan.w);
    o.forward = cam.forwardTan.xyz;
    o.jitter = cam.temporal.xy;
    o.eyeTime = cam.eyeTime;
    xy -= o.jitter;
    o.ray = o.forward + o.right.xyz * (xy.x * o.right.w) + o.up.xyz * (xy.y * o.up.w);
    return o;
}
