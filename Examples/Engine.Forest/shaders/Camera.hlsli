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
    float4 lamps[3];
};

float4 Project(Camera cam, float3 world)
{
    float3 d = world - cam.eyeTime.xyz;
    float z = dot(cam.forwardTan.xyz, d);
    float2 xy = float2(dot(cam.rightAspect.xyz, d) / cam.rightAspect.w, dot(cam.upGroups.xyz, d));
    // Reversed depth from 10 cm to the fog horizon. Match LinearDepth.
    return float4(xy / cam.forwardTan.w, .1 * (72 - z) / 71.9, z);
}

float4 ProjectLight(Camera cam, float3 world)
{
    float3 d = world - float3(0, 5, 0);
    return float4(dot(cam.lightRight.xyz, d) * cam.lightRight.w,
                  dot(cam.lightUp.xyz, d) * cam.lightUp.w,
                  0.5 - dot(cam.sunShadow.xyz, d) / 110, 1);
}
