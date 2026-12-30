#include "Surface.hlsli"
#include "Light.hlsli"
Texture2D<float4> maps[8] : register(t3);
SamplerState detailSampler : register(s11);

float4 SampleDetail(uint id, float2 uv)
{
#ifdef NGIN_OPENGL
    // GL core requires dynamically uniform sampler indices. Keep each
    // material lookup constant even when neighboring fragments disagree.
    switch (id)
    {
    case 0: return maps[0].SampleLevel(detailSampler, uv, 0);
    case 1: return maps[1].SampleLevel(detailSampler, uv, 0);
    case 2: return maps[2].SampleLevel(detailSampler, uv, 0);
    case 3: return maps[3].SampleLevel(detailSampler, uv, 0);
    case 4: return maps[4].SampleLevel(detailSampler, uv, 0);
    case 5: return maps[5].SampleLevel(detailSampler, uv, 0);
    case 6: return maps[6].SampleLevel(detailSampler, uv, 0);
    default: return maps[7].SampleLevel(detailSampler, uv, 0);
    }
#else
    return maps[NonUniformResourceIndex(min(id, 7u))].SampleLevel(detailSampler, uv, 0);
#endif
}

float4 main(Varyings input) : SV_Target0
{
    if (input.eyeTime.y < 0) clip(input.world.y);
    float3 N = normalize(input.normal);
    float3 L = input.sunShadow.xyz;
    float3 V = normalize(input.eyeTime.xyz - input.world);
    uint id = input.material;
    float3 tint = pow(saturate(input.tint), 2.2);
    float4 detail = SampleDetail(id, frac(input.uv));
    float2 footprint = fwidth(input.uv);
    float attenuation = id < 8 ? saturate(1.3 - max(footprint.x, footprint.y) * 8) : 0;
    float3 albedo = tint * lerp(1, detail.r / 0.7, attenuation);
    float3 dx = ddx(input.world), dy = ddy(input.world);
    float2 du = ddx(input.uv), dv = ddy(input.uv);
    float3 T = cross(dy, N) * du.x + cross(N, dx) * dv.x;
    float3 B = cross(dy, N) * du.y + cross(N, dx) * dv.y;
    float inv = rsqrt(max(max(dot(T,T), dot(B,B)), 1e-14));
    float2 slope = detail.gb * 2 - 1;
    N = normalize(N + (T * slope.x + B * slope.y) * inv * attenuation * 0.62);
    float diffuse = saturate(dot(N, L));
    float visibility = SunVisibility(input.light, saturate(dot(input.normal, L)), input.sunShadow.w);
    float3 sun = float3(2.45, 1.95, 1.40) * visibility;
    float3 sky = lerp(float3(0.15, 0.15, 0.20), float3(0.31, 0.44, 0.65), N.y * 0.5 + 0.5);
    float3 bounce = float3(0.105, 0.069, 0.030) * saturate(1 - N.y) * saturate(1.2 - input.world.y / 14);
    float ao = lerp(0.63, 1.0, smoothstep(0.0, 1.6, input.world.y));
    float3 color = albedo * (sun * diffuse + (sky + bounce) * ao);
    float rough = max(0.18, detail.a);
    float gloss = pow(saturate(dot(normalize(V + L), N)), lerp(100, 8, rough));
    color += sun * diffuse * gloss * lerp(0.16, 0.012, rough);
    if (id == 4) color += tint * float3(0.85, 0.74, 0.35) * saturate(dot(V, -L)) * visibility;
    if (id == 6) color += tint * float3(0.62, 0.49, 0.34) * saturate(-dot(N, L));
    if (id == 9) color = lerp(color, float3(0.27, 0.54, 0.68), 0.1 + 0.46 * pow(1 - abs(dot(V, N)), 4));
    if (id == 10) color = float3(5.2, 2.16, 0.47) * (1.0 + 0.4 * cos(input.eyeTime.w * 1.6));
    return float4(Haze(color, length(input.eyeTime.xyz - input.world), input.world.y), 1);
}
