#include "Camera.hlsli"
#include "Butterfly.hlsli"
struct Vertex
{
    float2 xy;
    float z;
    uint material;
    uint normal;
    uint tint;
};
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Vertex> mesh : register(t1);
StructuredBuffer<Vertex> woodland : register(t9);
StructuredBuffer<Vertex> understory : register(t10);

Vertex FetchVertex(uint id, Camera cam)
{
    [branch] if (id >= cam.pages.z) return understory[id - cam.pages.z];
    [branch] if (id >= cam.pages.y) return woodland[id - cam.pages.y];
    return mesh[id];
}

float3 Position(Vertex v) { return float3(v.xy, v.z); }

float3 FaceNormal(Vertex v)
{
    int3 signedNormal = int3(v.normal << 22, v.normal << 12, v.normal << 2) >> 22;
    float3 n = float3(signedNormal);
    return n * rsqrt(max(dot(n, n), 1));
}

float2 LeafUV(Vertex v, uint id)
{
    if ((v.material & 127) >= 19)
    {
        uint corner = id % 3;
        return float2(corner != 0, corner == 2);
    }
    if ((v.material & 127) == 17)
    {
        uint corner = id % 3;
        return float2(.5 * corner, corner == 1 ? 1 : 0);
    }
    float3 n = abs(FaceNormal(v));
    float3 p = Position(v);
    return (n.y >= max(n.x,n.z) ? p.xz : n.x > n.z ? p.zy : p.xy) * .46;
}

float3 Wind(Vertex v, Camera cam)
{
    float3 p = Position(v);
    float3 origin = p;
    float amount = 1;
    if (v.material & 128u)
    {
        // Unwrap the root into the nearest 16 m period. The same transform
        // applies to every corner, in shadow, color and both motion samples.
        float3 packedRoot = float3((v.material >> 8) & 255, (v.material >> 16) & 255, v.material >> 24);
        float3 root = packedRoot / 16;
        origin = root + 16 * round((p - root) / 16);
        float scatter = frac(dot(packedRoot.xz, float2(.1397, .6471)));
        float distanceXZ = length(cam.eyeTime.xz - origin.xz);
        amount = 1 - smoothstep(23 + scatter * 5, 37 + scatter * 4, distanceXZ);
        v.material &= 127;
        [branch] if (v.material >= 18)
            return origin + Flight(p - origin, scatter, v.material, cam.eyeTime.w) * amount;
    }
    if (v.material == 16) v.material = 2;
    if (v.material == 17) v.material = 3;
    if (v.material == 2 || v.material == 3 || v.material == 5 || v.material == 13)
    {
        float t = cam.eyeTime.w;
        float weight = (v.tint >> 24) / 255.0;
        // A gust travelling towards +X arrives first at the canopy. Secondary
        // oscillations break up the tips without pulling grass roots free.
        float wave = sin(dot(p.xz, float2(.51,.28)) - .085*p.y - 1.65*t);
        float flutter = sin(p.z*4.7 + p.y*3.1 - t * (v.material == 3 ? 5.1 : 3.6));
        float3 offset = 0;
        if (v.material == 2)
        {
            float sway = .105 * wave + weight * .046 * flutter;
            offset = float3(sway, -.035 * abs(wave) * weight, sway * .43);
        }
        else if (v.material == 13)
            offset = float3(.014, .008, .016) * weight * (wave + flutter);
        else
        {
            float sway = (v.material == 3 ? .078 : .049) * (wave + .36 * flutter);
            float3 a = p - (cam.eyeTime.xyz - float3(0,1.42,0));
            float3 b = p - cam.brush.xyz;
            float2 bend = a.xz * saturate(1 - dot(a,a)*1.24);
            bend += b.xz * saturate(1 - dot(b,b)*2.1) * cam.brush.w;
            bend *= .41;
            offset.xz = (float2(sway, sway*.47) + bend) * weight;
            offset.y = -weight * (.04 * abs(wave) + dot(bend,bend) * 1.9);
        }
        // Must stay inside Mesh.hpp MotionMargin for every gust and overlap.
        p += clamp(offset * cam.viewport.w, float3(-.42,-.21,-.37), float3(.42,.21,.37));
    }
    return origin + (p - origin) * amount;
}
