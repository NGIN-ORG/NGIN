#include "Surface.hlsli"
#include "Light.hlsli"
#include "Noise.hlsli"
Texture2D<float4> reflection : register(t3);
SamplerState waterSampler : register(s4);

float4 main(Varyings input) : SV_Target0
{
    float2 p = input.world.xz;
    float t = input.eyeTime.w;
    float3 V = normalize(input.eyeTime.xyz - input.world);
    float3 sun = input.sunShadow.xyz;
    float visibility = SunVisibility(input.light, sun.y, input.sunShadow.w);
    float distance = length(input.eyeTime.xyz - input.world);
    float ripple = Noise(p * float2(1.7, 5.2) + float2(t * 0.6, t * 1.1));
    float swell = Noise(p * float2(0.55, 1.8) - float2(t * 0.6, t * 0.37));
    float fine = Noise(p * float2(4, 17) + float2(-t, t * 1.23));
    float2 slope = float2(ripple + 0.4 * swell - 0.7, 0.6 * ripple + 0.78 * swell + 0.44 * fine - 0.91);
    float3 N = normalize(float3(0.21 * slope.x, 1, 0.33 * slope.y));
    float2 uv = input.position.xy * input.pixelSize;
    float2 offset = slope * float2(0.008, 0.035) * saturate(35 / distance);
    float4 mirrored = reflection.SampleLevel(waterSampler, saturate(uv + offset), 0);
    float3 sky = lerp(float3(0.25, 0.60, 0.91), float3(0.69, 0.92, 1.01), pow(1 - saturate(V.y), 4));
    float3 reflected = mirrored.rgb + (1 - mirrored.a) * sky;
    float fresnel = pow(1 - saturate(dot(N, V)), 4);
    float shallows = saturate(1.5 - length(p * float2(0.055, 0.08)) + 0.27 * (swell - 0.5));
    float3 sea = lerp(float3(0.009, 0.13, 0.23), float3(0.008, 0.50, 0.45), shallows);
    sea *= (0.32 + visibility * 0.68) * (0.76 + 0.26 * ripple + 0.18 * swell);
    float3 color = lerp(sea, reflected * float3(0.79, 0.98, 1.04), 0.13 + 0.48 * fresnel + 0.24 * mirrored.a);
    float shine = pow(saturate(dot(N, normalize(sun + V))), 128);
    float glint = smoothstep(0.74, 0.88, 0.27 * swell + 0.39 * ripple + 0.34 * fine);
    color += float3(1, 0.96, 0.76) * (shine * 6 + glint * 0.86) * visibility;
    if (input.material == 11)
        color = lerp(color, float3(0.83, 1.05, 0.98), smoothstep(0.26, 0.69, 0.55 * ripple + 0.45 * fine));
    return float4(Haze(color, distance * 0.72, 0), 1);
}
