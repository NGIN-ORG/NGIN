#include "SurfaceCache.hlsli"
#include "RayScene.hlsli"

float ClearSegment(float3 p,float3 to,float3 geometric)
{
    float3 delta=to-(p+geometric*.002);
    float d=length(delta);
    if(d<.003) return 1;
    float limit=d-.001;
    return TraceScene(p+geometric*.002,delta/d,limit)==Miss ? 1 : 0;
}
#define NGIN_PROBE_SEGMENT(p,q,n) ClearSegment(p,q,n)
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/ProbeLookup.hlsli"
Texture2D<float4> probes : register(t3);
RWTexture2D<float4> result : register(u8);

[numthreads(8,8,1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    Settings c=settings[0];
    skyView=c.camera;
    if(any(pixel>=Extent())) return;
    SamplePoint s=ReadSurface(pixel);
    float3 test=0;
    if(s.stone)
    {
        ProbeSample sample=SampleIrradiance(probes,s.pos,s.shading,s.n,c.roomOrigin.xyz,
                                           c.roomStep.xyz,int3(c.probeCounts.xyz)-1,0,true,0);
        test=sample.audit;
    }
    result[pixel]=float4(test,1);
}
