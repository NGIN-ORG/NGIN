#include "Camera.hlsli"
struct Vertex
{
    float3 position;
    uint material;
    float3 normal;
    uint tint;
};
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Vertex> mesh : register(t1);

float3 Wind(Vertex v, Camera cam)
{
    float3 p = v.position;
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
    return p;
}
