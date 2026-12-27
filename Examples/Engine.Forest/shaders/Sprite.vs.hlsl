#include "Camera.hlsli"
struct Sprite { float4 centerRadius; float4 tintKind; };
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Sprite> items : register(t1);
struct Vertex { float4 position : SV_Position; float2 uv : TEXCOORD0; nointerpolation float4 tintKind : TEXCOORD1; };
Vertex main(uint id : SV_VertexID, uint instance : SV_InstanceID)
{
    Vertex o;
    Sprite s = items[instance];
    Camera cam = view[0];
    o.uv = float2(id & 1, id >> 1) * 2 - 1;
    float3 offset = (cam.rightAspect.xyz*o.uv.x + cam.upGroups.xyz*o.uv.y) * s.centerRadius.w;
    o.position = Project(cam,s.centerRadius.xyz+offset);
    o.tintKind = s.tintKind;
    return o;
}
