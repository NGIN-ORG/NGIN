#define PROBE_FIELD
#define PIXEL_REFERENCE
#include "Bounce.hlsli"
#include "ProbeMap.hlsli"

RWTexture2D<float4> cache : register(u8);

static float3 activeSpacing;
float3 TraceProbe(float3 p,float3 d,uint sampleIndex,out float distance,out float inside)
{
    // The sample sequence belongs to the world, even as the outer grid moves.
    uint seed=MixBits(asuint(p.x)^MixBits(asuint(p.y))^MixBits(asuint(p.z))^sampleIndex);
    float3 L=Incident(p,d,seed,distance,inside);
    // Keep an open direction from dominating the visibility moments near
    // a wall. The transport itself still tests the full path.
    distance=min(distance,2.5*length(activeSpacing));
    return L;
}
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/ProbeIntegrate.hlsli"

[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID,uint lane : SV_GroupIndex)
{
    Settings c=settings[0];
    skyView=c.camera;
    bool outdoor=group.x>=uint(c.probeCounts.x*c.probeCounts.z);
    ProbeMap m=SelectProbes(c.roomOrigin,c.roomStep,c.outerOrigin,c.probeCounts,outdoor);
    uint column=group.x-m.column;
    float3 p=m.origin+m.spacing*float3(column%uint(m.count.x),group.y,column/uint(m.count.x));
    activeSpacing=m.spacing;
    IntegrateProbe(group.xy,lane,p,uint(c.roomStep.w));
}
