#include "Inputs.hlsli"
#include "Surface.hlsli"
#include "Probes.hlsli"
Surface ShadeVertex(uint id)
{
    Camera cam = view[0];
    Vertex v = FetchVertex(id,cam);
    Surface o;
#ifdef WRITE_DIAGNOSTICS
    // Both geometry paths use the same three consecutive corners. Zero
    // denotes uncovered sky. Indirect compaction never changes this ordinal.
    o.sourceTriangle = id / 3 + 1;
#endif
    o.world = Wind(v, cam);
    Vertex animated = v;
    v.material &= 127;
    float3 rest = Position(v);
    o.position = Project(cam, o.world);
    // Let incoming columns settle outside the transition. A page tag can
    // change there without changing lighting in the far representation.
    float reach = 1 - smoothstep(59,76,length(rest.xz-cam.eyeTime.xz));
    float4 probe = OpenSky;
    [branch] if (reach > 0) probe = lerp(OpenSky, Indirect(rest, cam.temporal.w),reach);
    o.light = float4(ProjectLight(cam, o.world, false).xyz, probe.x);
    o.localLight = float4(LightUV(cam, o.world, true), probe.yz);
    o.normal = FaceNormal(v);
    float3 color = float3(v.tint & 255, (v.tint >> 8) & 255, (v.tint >> 16) & 255) / 255.0;
    o.tint = float4(color * color, probe.w);
    if (v.material == 3 || v.material == 17)
        o.tint.rgb *= lerp(float3(.21,.32,.23), float3(1.38,1.19,.94), (v.tint >> 24) / 255.0);
    if (v.material == 2 || v.material == 16)
        o.tint.rgb *= lerp(float3(.12,.22,.29), float3(1.35,1.25,1.02), (v.tint >> 24) / 255.0);
    o.sunShadow = cam.sunShadow;
    o.eyeDay = float4(cam.eyeTime.xyz, cam.viewport.z);
    uint layer = id < cam.pages.x ? 0 : id < cam.pages.y ? 1 : id < cam.pages.z ? 2 : 3;
    o.material = v.material | (layer << 8) | (cam.pages.w << 16);
    o.lightRight = cam.lightRight.xyz * cam.lightRight.w;
    o.lightUp = cam.lightUp.xyz * cam.lightRight.w;
    o.amber = cam.amber;
    o.previousTime = float4(0,0,0,cam.eyeTime.w);
#ifdef WRITE_MOTION
    if (cam.temporal.z != 0)
        o.previousTime.xyz = ProjectXYW(view[1], Wind(animated, view[1]));
#endif
    // Project on the widest plane of each leaf in its rest pose so the
    // markings follow the branch without stretching along steep needles.
    o.canopy = float4(LeafUV(v,id), 1.0 / cam.viewport.xy);
    return o;
}
