// Matches NGIN::Renderer::Detail::Surface. One immutable row per mesh.
struct Surface
{
    float4 baseColor;
    float4 emissionRoughness;
    float4 factors;
    uint4 maps;
};
StructuredBuffer<Surface> surfaces : register(t4);

#define NGIN_SURFACE
#include "ThreeD.vs.hlsl"
