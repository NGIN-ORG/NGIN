#include "Sampling.hlsli"

float4 main(float2 uv : TEXCOORD0, float4 tint : COLOR0) : SV_Target0
{
    return image.Sample(imageFilter, uv).r * tint;
}
