#include "SurfaceCache.hlsli"
#ifdef HARDWARE_TRACE
// Only visibility matters here. Stop at the first blocker without fetching
// triangle materials or finding the closest hit.
RaytracingAccelerationStructure scene : register(t7);
static const uint Miss=0xffffffffu;

uint TraceScene(float3 from,float3 dir,float distance)
{
    RayDesc r={from,.001,dir,distance};
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_FORCE_OPAQUE> q;
    q.TraceRayInline(scene,RAY_FLAG_NONE,0xff,r);
    while(q.Proceed()) {}
    return q.CommittedStatus()==COMMITTED_TRIANGLE_HIT ? 0u : Miss;
}
#else
#include "RayScene.hlsli"
#endif
#include "LocalLight.hlsli"

RWTexture2D<float4> local : register(u8);

// Evaluate the actual receiver behind each half-rate sample. Direct light
// must not inherit the patch centroid, the wide filter or temporal history.
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id*2>=Extent())) return;
    SamplePoint s=ReadSurface(PixelOf(id));
    float3 light=0;
    if(s.key) light=LocalLight(s.pos+s.n*.014,s.n);
    local[id]=float4(light,s.key!=0);
}
