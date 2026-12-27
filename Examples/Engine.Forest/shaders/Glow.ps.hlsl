Texture2D<float4> radiance : register(t0);
SamplerState imageSampler : register(s1);

float3 Bright(float2 uv)
{
    float3 c = radiance.SampleLevel(imageSampler, uv, 0).rgb;
    float peak = max(c.r, max(c.g,c.b));
    return c * smoothstep(.95, 2.45, peak);
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    uint w, h;
    radiance.GetDimensions(w,h);
    float2 pixel = 1.0 / float2(w,h);
    // Prefilter 4x4 source texels before the horizontal blur. This lets
    // individual sunlit leaves brighten the air as the branch moves.
    float3 total = 0;
    [unroll] for (int i = -4; i <= 4; ++i)
    {
        float2 at = uv + pixel * float2(i*4,0);
        float3 c = Bright(at-pixel) + Bright(at+pixel);
        c += Bright(at+pixel*float2(-1,1)) + Bright(at+pixel*float2(1,-1));
        total += c * (5-abs(i));
    }
    return float4(total * .01, 1);
}
