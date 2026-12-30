#include "Geometry.hlsli"
#include "Surface.hlsli"

Pixel main(uint id : SV_VertexID, uint object : SV_InstanceID)
{
    Camera c = view[0];
    Vertex v = vertices[id];
    Instance m = instances[object];
    float3 world = Place(v, m, c.eyeTime.w*c.params.w);
    float3 delta = world - c.eyeTime.xyz;
    float z = dot(c.forwardTan.xyz, delta);
    float2 xy = float2(dot(c.rightAspect.xyz, delta) / c.rightAspect.w, dot(c.upDebug.xyz, delta));

    // Cofactor matrix, including orientation reversal for mirrored placements.
    float3 a = m.rowX.xyz, b = m.rowY.xyz, d = m.rowZ.xyz;
    float3 localNormal = float3(v.nx,v.ny,v.nz);
    float3 n = float3(dot(cross(b,d),localNormal), dot(cross(d,a),localNormal), dot(cross(a,b),localNormal));
    n *= dot(a,cross(b,d)) < 0 ? -1 : 1;

    Pixel o;
    o.position = float4(xy / c.forwardTan.w, 0.045, z);
    o.world = world;
    o.normal = n * rsqrt(max(dot(n,n),1e-14));
    o.uv = float2(v.u,v.v);
    o.color = float4(v.r,v.g,v.b,1) * m.tint;
    o.camera = float4(c.eyeTime.xyz, c.upDebug.w);
    o.surface = m.surface;
    o.emissionMetal = m.emissionMetal;
    o.localWind = float4(v.x,v.y,v.z,v.wind);
    o.climate = ToClimate(c);
    o.viewport = c.resolution.xy*c.resolution.z;
    o.forwardTan = c.forwardTan;
    return o;
}
