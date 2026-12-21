Texture2D<float> shadowMap : register(t2);

float SunVisibility(float3 light, float cosine, float strength)
{
    if (strength == 0 || any(abs(light.xy) > 0.99) || light.z < 0 || light.z > 1) return 1;
    uint w, h;
    shadowMap.GetDimensions(w, h);
    float2 pixel = (light.xy * float2(0.5, -0.5) + 0.5) * float2(w, h) - 0.5;
    float2 f = frac(pixel);
    // Plane-dependent receiver bias, expressed in world texels of the light frustum.
    float slope = min(3.0, sqrt(saturate(1 - cosine * cosine)) / max(cosine, 0.08));
    float reference = light.z - (0.50 + 1.25 * slope) * (46.0 / (80.0 * w));
    float visible = 0;
    [unroll] for (int y = -1; y <= 2; ++y)
        [unroll] for (int x = -1; x <= 2; ++x)
        {
            float2 weight = saturate(2 - abs(float2(x, y) - f));
            int2 texel = clamp(int2(pixel) + int2(x, y), 0, int2(w, h) - 1);
            float z = shadowMap.Load(int3(texel, 0));
            visible += weight.x * weight.y * (z >= reference ? 1 : 0);
        }
    return lerp(1, visible / 9, strength);
}

float3 Haze(float3 color, float distance, float height)
{
    float fog = max(distance - 26, 0);
    float amount = 1 - exp(-0.0015 * fog - 0.00019 * fog * fog);
    return lerp(color, lerp(float3(0.55, 0.76, 0.87), float3(0.34, 0.56, 0.78), saturate(height / 30)), amount);
}
