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
    if (v.material == 2 || v.material == 3 || v.material == 5)
    {
        float t = cam.eyeTime.w;
        float gust = sin(p.x*.62 + p.z*.38 - t*1.72) + .36*sin(p.z*2.7 + p.y*3.1 - t*4.4);
        // The tint high byte pins grass and flower roots in both render passes.
        float amplitude = v.material == 2 ? .14 : .065 * ((v.tint >> 24) / 255.0);
        p.xz += float2(1, .48) * (gust * amplitude * cam.viewport.w);
    }
    return p;
}
