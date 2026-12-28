#include "Coverage.hlsli"
float4 main(float4 at : SV_Position, float4 previous : TEXCOORD0,
            nointerpolation float2 inverseExtent : TEXCOORD1, float2 foliage : TEXCOORD2,
            nointerpolation uint material : TEXCOORD3) : SV_Target0
{
    LeafCoverage(foliage, material);
    // Both depths are linear camera-space distances. Interpolate the old
    // clip position first, then divide by W at the current covered sample.
    float2 oldUV = previous.xy * float2(.5, -.5) / max(.1,previous.w) + .5;
    float linearDepth = 7.2 / (.1 + at.z * 71.9);
    return float4(clamp(oldUV - at.xy * inverseExtent, -2, 2), previous.w, linearDepth);
}
