#include "Daylight.hlsli"

float Cloud(float2 p)
{
    float density = 0;
    float weight = 0.531;
    [unroll] for (int i = 0; i < 5; ++i)
    {
        density += Noise(p) * weight;
        p = mul(float2x2(1.81,-1.03,1.03,1.81),p) + 1.74;
        weight *= 0.49;
    }
    return density;
}

float4 main(float4 position : SV_Position, float3 direction : TEXCOORD0,
            nointerpolation float seconds : TEXCOORD1) : SV_Target0
{
    float3 ray = normalize(direction);
    float h = saturate(ray.y);
    float3 air = Horizon(ray);
    float3 blue = lerp(air, float3(0.085,0.27,0.64), 1 - exp(-4.75 * h));
    float glow = saturate(dot(ray, Sun));
    blue += float3(1,0.91,0.8) * (0.28 * pow(glow,13) + 1.55 * pow(glow,160) +
                                38 * smoothstep(0.99994,0.999986,glow));

    // Two drifting layers. The slope toward the sun controls the bright rims.
    float2 at = ray.xz * (1.42 / (0.12 + h)) + float2(seconds * 0.008, 1.65);
    float cloud = Cloud(at);
    float sunward = Cloud(at + Sun.xz * 0.24);
    float edgeLight = saturate(0.47 + 3.2 * (cloud - sunward));
    float3 cloudColor = lerp(float3(0.63,0.72,0.87),float3(2.6,2.52,2.44),edgeLight);
    float veil = Noise(at * float2(0.51, 4.65) - seconds * 0.013);
    blue = lerp(blue, float3(1.05,1.15,1.22), 0.26 * veil * veil);
    blue = lerp(blue,cloudColor, smoothstep(0.49,0.65,cloud) * smoothstep(0.01,0.22,h));

    // Distant ridges sit beyond the last authored terrain. No collision or
    // shadow casting is inferred from this optical backdrop.
    float ridge = Noise(ray.xz * 6.7 + 4.12) * 0.045 + Noise(ray.xz * 17.6) * 0.016;
    float texture = Noise(ray.xz * 154) * 0.0022;
    float farEdge = 0.016 + ridge + texture;
    float nearEdge = -0.035 + Noise(ray.xz * 5.2) * 0.069 + 2.45 * texture;
    float3 farColor = lerp(float3(0.13,0.22,0.30), air, 0.45);
    float3 nearColor = lerp(float3(0.035,0.09,0.052), air, 0.27 + texture * 12);
    blue = lerp(farColor,blue,smoothstep(farEdge-0.001,farEdge+0.001,ray.y));
    blue = lerp(nearColor,blue,smoothstep(nearEdge-0.001,nearEdge+0.001,ray.y));
    return float4(blue,1);
}
