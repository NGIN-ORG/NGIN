#include "Noise.hlsli"
float4 main(float4 position : SV_Position, float3 direction : TEXCOORD0, nointerpolation float4 sunTime : TEXCOORD1) : SV_Target0
{
    float3 ray = normalize(direction);
    float height = saturate(ray.y);
    float sun = saturate(dot(ray, sunTime.xyz));
    float3 sky = lerp(float3(0.96, 1.05, 1.07), float3(0.033, 0.26, 0.74), 1 - exp(-height * 10));
    float2 p = ray.xz / (height + 0.065) * float2(1.0, 1.35) + float2(sunTime.w * 0.017, 1.6);
    float clouds = Noise(p) * 0.54 + Noise(p * 2.1) * 0.26 + Noise(p * 4.3) * 0.13 + Noise(p * 9.5) * 0.07;
    float coverage = smoothstep(0.52, 0.68, clouds) * smoothstep(0, 0.11, height);
    sky = lerp(sky, float3(1.63, 1.53, 1.37), coverage * 0.81);
    sky += float3(1, 0.76, 0.46) * (0.34 * pow(sun, 5) + 3.2 * pow(sun, 256));
    return float4(sky, 1);
}
