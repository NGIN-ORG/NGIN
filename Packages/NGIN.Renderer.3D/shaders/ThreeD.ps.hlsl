#include "../../NGIN.Renderer/shaders/Texture.hlsli"
#include "ThreeD.hlsli"

float4 main(Varyings input) : SV_Target0
{
    // The v1 pack stores XYZ UV. Derive a flat normal after the model transform
    // so mirrored and non-uniformly scaled meshes receive the same world light.
    float3 n = normalize(cross(ddy(input.relative), ddx(input.relative)));
    float3 sky = lerp(float3(0.31, 0.27, 0.23), float3(0.65, 0.77, 0.94), n.y * 0.5 + 0.5);
    float sun = saturate(dot(n, normalize(float3(-0.65, 0.8, 0.55))));
    float3 light = sky + sun * float3(0.84, 0.75, 0.59);
    float4 color = albedo.Sample(pointSampler, input.uv) * input.material;
    clip(color.a - CoverageThreshold(input.position.xy));
    return float4(color.rgb * light, 1);
}
