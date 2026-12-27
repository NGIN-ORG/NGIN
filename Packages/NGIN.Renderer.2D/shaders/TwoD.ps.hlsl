#include "../../NGIN.Renderer/shaders/Texture.hlsli"
#include "TwoD.hlsli"

float4 main(Varyings input) : SV_Target0
{
    float4 color = albedo.Sample(pointSampler, input.uv) * input.material;
    return float4(color.rgb * color.a, color.a);
}
