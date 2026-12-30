#define MEADOW_CLOUDS
#include "Daylight.hlsli"

// Integrate the same moving density seen from the ground toward the sun.
float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0,
            nointerpolation Climate climate) : SV_Target0
{
    skyView = FromClimate(climate);
    float2 ground = (uv - 0.5) * 640;
    if (skyView.cascades.x > 0)
        ground += skyView.shadow.xz;
    float transmittance = CloudShadow(float3(ground.x,0,ground.y));
    return float4(transmittance.xxx,1);
}
