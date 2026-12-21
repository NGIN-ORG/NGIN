float Hash(float2 p)
{
    float3 a = frac(p.xyx * float3(0.1031, 0.11369, 0.13787));
    a += dot(a, a.yzx + 19.19);
    return frac((a.x + a.y) * a.z);
}

float Noise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(i), Hash(i + float2(1,0)), f.x),
                lerp(Hash(i + float2(0,1)), Hash(i + 1), f.x), f.y);
}
