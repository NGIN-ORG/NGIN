#include "Field.hlsli"
#include "TileMask.hlsli"
Texture2D<float4> tuft : register(t3);
SamplerState bladeSampler : register(s4);

void main(GrassPixel p)
{
    TileMask(p.position.xy,p.mask.xy);
    clip(tuft.Sample(bladeSampler,p.uv).a-.43);
}
