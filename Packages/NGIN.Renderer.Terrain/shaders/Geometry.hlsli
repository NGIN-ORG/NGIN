#include "Daylight.hlsli"

struct Vertex
{
    // Scalar fields maintain the source stride on both graphics APIs.
    float x,y,z, nx,ny,nz, u,v, r,g,b, wind;
};

struct Instance
{
    float4 rowX, rowY, rowZ;
    float4 tint;
    float4 surface; // model, roughness, normal strength, opacity threshold
    float4 emissionMetal;
};

StructuredBuffer<Camera> view : register(t0);
#ifndef WORLD_TILE
StructuredBuffer<Vertex> vertices : register(t1);
StructuredBuffer<Instance> instances : register(t2);
#endif

float3 Place(Vertex v, Instance m, float seconds)
{
    float4 p = float4(v.x,v.y,v.z,1);
    float3 world = float3(dot(m.rowX, p), dot(m.rowY, p), dot(m.rowZ, p));
    // Both passes sample the same gusts in world space. Keep the roots and
    // anchored parts still. Each gust crosses the meadow before it subsides.
    if (v.wind > 0)
    {
        float phase = dot(world.xz, float2(0.61, 0.39)) - 1.65 * seconds;
        float gust = 0.57 + 0.43 * sin(phase * 0.73);
        float flutter = sin(phase * 4.65 + 1.82 * world.y + sin(phase + 2.1 * world.z));
        float bend = (sin(phase) + 0.29 * flutter) * gust;
        float amount = v.wind * (m.surface.x >= 106 ? 0.073 : 0.108);
        world += amount * float3(0.6 + bend, -0.13 * bend * bend, 0.35 * bend + 0.18 * flutter);
    }
    return world;
}
