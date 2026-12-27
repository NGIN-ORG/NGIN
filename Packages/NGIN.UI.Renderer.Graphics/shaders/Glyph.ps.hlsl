#include "Overlay.hlsli"
#include "Sampling.hlsli"

float4 main(OverlayVaryings input) : SV_Target0
{
    return image.Sample(imageFilter, input.uv).r * input.color;
}
