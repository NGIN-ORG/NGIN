#include "../../NGIN.Renderer/shaders/Texture.hlsli"
#include "ThreeD.hlsli"

float4 main(Varyings input) : SV_Target0
{
    float alpha = albedo.Sample(pointSampler, input.uv).a * input.material.a;
    clip(alpha - CoverageThreshold(input.position.xy));
    const float coverage = .125;
    return float4(float3(1,.54,.085) * coverage, coverage);
}
