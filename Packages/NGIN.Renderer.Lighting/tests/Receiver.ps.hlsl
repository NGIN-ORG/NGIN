#include "../shaders/Lighting.hlsli"

float4 main(float4 screen : SV_Position) : SV_Target0
{
    float3 pos = float3((screen.xy - 8) * .25, -2);
    float3 n = float3(0, 0, 1);
    float3 irradiance = LocalIrradiance(pos, n);
    float3 radiance = LocalLighting(pos, n, n, 0, .7, .5, .2);
    float3 fog = FogScattering(pos, normalize(-pos));
    return float4(irradiance.rg, radiance.b, fog.r);
}
