#include "SurfaceCache.hlsli"
RWStructuredBuffer<uint> owners : register(u3);

void PlacePatch(uint2 id,SamplePoint s)
{
    // Keep tracing from a real receiver. On curved stone, changing the
    // winning pixel randomly can alternate between two tangent planes
    // and reject a patch's history even with a perfectly stationary view.
    // Choose the closest representative to the cell center instead.
    uint code=id.x+(id.y<<12);
    uint rank=MixBits(code^MixBits(settings[0].counts.y))&0xfe000000u;
    if(s.crown || (s.stone && settings[0].tuning.z))
    {
        float3 delta=frac(s.pos/s.size)-.5;
        // Leave the all-ones sentinel unreachable at the maximum extent.
        rank=min(254u,(uint)(dot(delta,delta)*340))<<24;
    }
    uint start=Bucket(s.key);
    [unroll] for(uint i=0;i<Ways;i++)
    {
        uint slot=2*(start+i);
        if(owners[slot]==s.key)
        {
            InterlockedMin(owners[slot+1],rank|code);
            break;
        }
    }
}

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    SamplePoint s=ReadSurface(PixelOf(id));
    if(!s.key) return;
    PlacePatch(id,s);
    if(s.parentWeight>0) PlacePatch(id,ParentPatch(s));
}
