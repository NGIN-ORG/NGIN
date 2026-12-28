#include "Inputs.hlsli"
#include "Surface.hlsli"
#include "Probes.hlsli"
Surface ShadeVertex(uint id)
{
    Camera cam = view[0];
    Vertex v = mesh[id];
    Surface o;
    o.world = Wind(v, cam);
    v.material &= 127;
    float3 rest = Position(v);
    o.position = Project(cam, o.world);
    // Use spare interpolator channels. Keep the 16-location varying limit.
    float4 probe = Indirect(rest, cam.temporal.w);
    o.light = float4(ProjectLight(cam, o.world, false).xyz, probe.x);
    o.localLight = float4(LightUV(cam, o.world, true), probe.yz);
    int3 signedNormal = int3(v.normal << 22, v.normal << 12, v.normal << 2) >> 22;
    float3 normal = float3(signedNormal);
    o.normal = normal * rsqrt(max(dot(normal, normal), 1));
    float3 color = float3(v.tint & 255, (v.tint >> 8) & 255, (v.tint >> 16) & 255) / 255.0;
    o.tint = float4(color * color, probe.w);
    if (v.material == 3)
        o.tint.rgb *= lerp(float3(.08,.14,.16), float3(1.38,1.19,.94), (v.tint >> 24) / 255.0);
    if (v.material == 2)
        o.tint.rgb *= lerp(float3(.12,.22,.29), float3(1.35,1.25,1.02), (v.tint >> 24) / 255.0);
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
    float3 n = abs(o.normal);
    o.canopy = n.y >= max(n.x,n.z) ? rest.xz : n.x > n.z ? rest.zy : rest.xy;
    return o;
}
