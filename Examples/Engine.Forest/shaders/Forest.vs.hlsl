#include "Inputs.hlsli"
#include "Surface.hlsli"
#ifdef NGIN_OPENGL
// Pull the ordinal for mesh (t1) from a matching integer attribute. This
// avoids the Mesa D3D12 indirect draw rewrite for system vertex IDs.
Surface main([[vk::location(1)]] uint id : NGIN_VERTEX_ID)
#else
Surface main(uint id : SV_VertexID)
#endif
{
    Camera cam = view[0];
    Vertex v = mesh[id];
    Surface o;
    o.world = Wind(v, cam);
    o.position = Project(cam, o.world);
    o.light = ProjectLight(cam, o.world).xyz;
    o.normal = v.normal;
    float3 color = float3(v.tint & 255, (v.tint >> 8) & 255, v.tint >> 16) / 255.0;
    o.tint = color * color;
    o.sunShadow = cam.sunShadow;
    o.eyeDay = float4(cam.eyeTime.xyz, cam.viewport.z);
    o.material = v.material;
    o.lightRight = cam.lightRight.xyz * cam.lightRight.w;
    o.lightUp = cam.lightUp.xyz * cam.lightUp.w;
    return o;
}
