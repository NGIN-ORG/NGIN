#include "Inputs.hlsli"
#include "Surface.hlsli"

Varyings Transform(uint id, bool mirror)
{
    Camera cam = view[0];
    Vertex vertex = mesh[id];
    Varyings o;
    Animate(vertex, cam.eyeTime.w);
    o.world = vertex.position;
    float3 p = o.world;
    o.eyeTime = cam.eyeTime;
    if (mirror)
    {
        p.y = -p.y;
        o.eyeTime.y = -o.eyeTime.y;
    }
    o.position = Project(cam, p);
    o.uv = float2(vertex.u, vertex.v);
    o.normal = vertex.normal;
    o.material = vertex.surface;
    o.tint = vertex.tint;
    o.light = ProjectLight(cam, o.world).xyz;
    o.sunShadow = cam.sunShadow;
    o.pixelSize = cam.viewport.zw;
    return o;
}
