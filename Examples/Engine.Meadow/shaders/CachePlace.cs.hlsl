#include "SurfaceCache.hlsli"
RWStructuredBuffer<uint> owners : register(u3);

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id*2>=Extent())) return;
    SamplePoint s=ReadSurface(PixelOf(id));
    if(!s.key) return;
    // A permutation is unnecessary when an atomic reduction selects the
    // lowest random rank. Tie-break by pixel for repeatable still frames.
    uint code=id.x+(id.y<<12);
    uint rank=MixBits(code^MixBits(settings[0].counts.y))&0xfe000000u;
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
