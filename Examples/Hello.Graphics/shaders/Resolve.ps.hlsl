Texture2D<float4> radiance : register(t0);
Texture2D<float> depth : register(t1);

float4 main(float4 position : SV_Position) : SV_Target0
{
    const int3 pixel = int3(position.xy, 0);
    const float z = depth.Load(pixel);
    const float3 light = radiance.Load(pixel).rgb;
    // The test scene has a single depth plane. Expose a mismatch as magenta.
    if (z != (light.g > 0 ? 0.5 : 0.0))
        return float4(1, 0, 1, 1);
    return float4(light * 0.25, 1);
}
