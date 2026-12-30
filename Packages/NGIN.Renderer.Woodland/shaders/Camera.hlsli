// The camera packet is shared by the culling, shadow, sky and scene passes.
struct Camera
{
    float4 eyeTime;
    float4 forwardTan;
    float4 rightAspect;
    float4 upGroups;
    float4 sunShadow;
    float4 lightRight;
    float4 lightUp;
    float4 viewport;
    float4 amber;
    float4 lamps[32];
    float4 shadowCenters;
    float4 brush;
    float4 temporal;
    float4 region;
    uint4 pages; // First distant, full, fine vertex and diagnostic mode.
};

float3 ProjectXYW(Camera cam, float3 world)
{
    float3 d = world - cam.eyeTime.xyz;
    float z = dot(cam.forwardTan.xyz, d);
    float2 xy = float2(dot(cam.rightAspect.xyz, d) / cam.rightAspect.w, dot(cam.upGroups.xyz, d));
    return float3(xy / cam.forwardTan.w + cam.temporal.xy * z, z);
}

float4 Project(Camera cam, float3 world)
{
    float3 clipXYW = ProjectXYW(cam, world);
    float z = clipXYW.z;
    // Reversed depth from 10 cm to the fog horizon. Match LinearDepth.
    return float4(clipXYW.xy, .1 * (176 - z) / 175.9, z);
}

float2 LightUV(Camera cam, float3 world, bool detail)
{
    float2 center = detail ? cam.shadowCenters.zw : cam.shadowCenters.xy;
    float scale = detail ? cam.lightUp.w : cam.lightRight.w;
    float2 xy = float2(dot(cam.lightRight.xyz, world), dot(cam.lightUp.xyz, world));
    return (xy - center) * scale;
}

float LightDepth(Camera cam, float3 world)
{
    float3 delta = world - floor(cam.eyeTime.xyz / 8) * 8;
    return 0.5 - dot(cam.sunShadow.xyz, delta) / 192;
}

float4 ProjectLight(Camera cam, float3 world, bool detail)
{
    return float4(LightUV(cam, world, detail), LightDepth(cam, world), 1);
}
