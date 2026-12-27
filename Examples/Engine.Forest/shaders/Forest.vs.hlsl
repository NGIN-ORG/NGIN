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
    o.light = ProjectLight(cam, o.world, false).xyz;
    o.localLight = LightUV(cam, o.world, true);
    o.normal = v.normal;
    float3 color = float3(v.tint & 255, (v.tint >> 8) & 255, (v.tint >> 16) & 255) / 255.0;
    o.tint = color * color;
    if (v.material == 3)
        o.tint *= lerp(float3(.08,.14,.16), float3(1.38,1.19,.94), (v.tint >> 24) / 255.0);
    if (v.material == 2)
        o.tint *= lerp(float3(.12,.22,.29), float3(1.35,1.25,1.02), (v.tint >> 24) / 255.0);
    o.sunShadow = cam.sunShadow;
    o.eyeDay = float4(cam.eyeTime.xyz, cam.viewport.z);
    o.material = v.material;
    o.lightRight = cam.lightRight.xyz * cam.lightRight.w;
    o.lightUp = cam.lightUp.xyz * cam.lightRight.w;
    o.amber = cam.amber;
    o.lamps = cam.lamps;
    o.seconds = cam.eyeTime.w;
    // Project on the widest plane of each leaf in its rest pose so the
    // markings follow the branch without stretching along steep needles.
    float3 n = abs(v.normal);
    o.canopy = n.y >= max(n.x,n.z) ? v.position.xz : n.x > n.z ? v.position.zy : v.position.xy;
    return o;
}
