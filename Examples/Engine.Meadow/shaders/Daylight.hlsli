// Metre scale, Y up. Constant world-space shadow projection avoids camera
// shimmer and includes the gate, the entire trail and the close treeline.
static const float3 Sun = normalize(float3(0.66, 0.79, -0.36));
static const float3 LightRight = normalize(cross(float3(0, 1, 0), Sun));
static const float3 LightUp = cross(Sun, LightRight);

struct Camera
{
    float4 eyeTime;
    float4 forwardTan;
    float4 rightAspect;
    float4 upDebug;
    float4 region;
    float4 resolution;
};

float3 ProjectShadow(float3 world)
{
    return float3(dot(world, LightRight) / 23, dot(world, LightUp) / 23, 0.5 - dot(world, Sun) / 96);
}

float Hash(float2 p)
{
    float3 q = frac(p.xyx * float3(0.1031, 0.1030, 0.0973));
    q += dot(q, q.yzx + 33.33);
    return frac((q.x + q.y) * q.z);
}

float Noise(float2 p)
{
    float2 g = floor(p);
    float2 f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(g), Hash(g + float2(1,0)), f.x),
                lerp(Hash(g + float2(0,1)), Hash(g + 1), f.x), f.y);
}

float3 Horizon(float3 ray)
{
    float cosine = saturate(dot(ray, Sun));
    return float3(0.68, 0.79, 0.91) + float3(0.44, 0.35, 0.27) * cosine * cosine;
}
