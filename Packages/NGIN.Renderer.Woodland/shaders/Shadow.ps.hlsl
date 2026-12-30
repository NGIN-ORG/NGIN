#include "Coverage.hlsli"
void main(float4 at : SV_Position, float2 foliage : TEXCOORD0, nointerpolation uint material : TEXCOORD1)
{
    LeafCoverage(foliage, material);
}
