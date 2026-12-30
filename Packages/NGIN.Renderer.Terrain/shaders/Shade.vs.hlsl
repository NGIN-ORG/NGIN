#include "Geometry.hlsli"

struct Caster
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float2 mask : TEXCOORD1;
};

Caster main(uint id : SV_VertexID, uint object : SV_InstanceID)
{
    Instance m = instances[object];
    Vertex v = vertices[id];
    Caster o;
    Camera c = view[0];
    o.position = float4(SunProjection(Place(v,m,c.eyeTime.w*c.params.w),c.sun.xyz,c.shadow,c.resolution.w,c.cascades.y),1);
    o.uv = float2(v.u, v.v);
    o.mask = float2(m.tint.a,m.surface.w);
    return o;
}
