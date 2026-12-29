#include "SurfaceCache.hlsli"
#define RC_BUILD
#include "SplitRC.hlsli"

// Sorted set per bucket. Insertion order cannot change the resident keys.
// This matches the bounded replacement policy in CacheKeys.cs.hlsl.
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    SamplePoint s=ReadSurface(PixelOf(id));
    if(!s.key || !s.stone) return;
    uint face=RcFace(s.n);
    [unroll] for(uint level=0;level<3;level++)
    {
        uint key=RcKeyAt(level,s.pos,face);
        uint base=RcBucket(level,key);
        [loop] for(uint i=0;i<RcWays;i++)
        {
            uint old;
            InterlockedMax(rcTable[2*(base+i)],key,old);
            if(old==key || !old) break;
            key=min(old,key);
        }
        if(RcDebug()==40) break;
    }
}
