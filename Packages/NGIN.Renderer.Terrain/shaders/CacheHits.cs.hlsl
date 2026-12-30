#include "SurfaceCache.hlsli"
#include "Secondary.hlsli"

StructuredBuffer<uint> winners : register(t3);
StructuredBuffer<Secondary> proposals : register(t4);
RWStructuredBuffer<Secondary> hits : register(u5);

// Each lane owns its entire destination. The preceding ray dispatch
// finished all reads of the old table before this pass began.
[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    Secondary old=(Secondary)0;
    if(settings[0].counts.y && !settings[0].reuse.z) old=hits[id];
    uint index=winners[id];
    if(index==0xffffffffu)
    {
        if(++old.idle>24) old=(Secondary)0;
        hits[id]=old;
        return;
    }
    Secondary sampleHit=proposals[index & 0x7ffffu];
    if(Compatible(old,sampleHit.key,sampleHit.pos,sampleHit.normal))
    {
        sampleHit.age=min(old.age+1,min(settings[0].tuning.y,16u));
        sampleHit.incoming=lerp(old.incoming,sampleHit.incoming,rcp(float(sampleHit.age)));
    }
    hits[id]=sampleHit;
}
