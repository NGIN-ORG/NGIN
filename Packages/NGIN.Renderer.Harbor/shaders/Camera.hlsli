// The same explicit float4 rows feed compute culling, shadow rendering, the
// mirrored camera and the main view. Forward distance is positive in front.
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
};

float4 Project(Camera cam, float3 world)
{
    float3 d = world - cam.eyeTime.xyz;
    float z = dot(cam.forwardTan.xyz, d);
    float2 xy = float2(dot(cam.rightAspect.xyz, d) / cam.rightAspect.w, dot(cam.upGroups.xyz, d));
    // Infinite far plane and reversed depth, with a 10 cm near plane.
    return float4(xy / cam.forwardTan.w, 0.1, z);
}

float4 ProjectLight(Camera cam, float3 world)
{
    float3 d = world - float3(0, 5, 0);
    return float4(dot(cam.lightRight.xyz, d) * cam.lightRight.w,
                  dot(cam.lightUp.xyz, d) * cam.lightUp.w,
                  0.5 - dot(cam.sunShadow.xyz, d) / 80, 1);
}
