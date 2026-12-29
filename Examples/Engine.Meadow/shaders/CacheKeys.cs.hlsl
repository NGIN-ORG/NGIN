#include "SurfaceCache.hlsli"
RWStructuredBuffer<uint> owners : register(u3);

// Keep the four largest distinct keys in descending order. This bounded
// insertion commutes across workgroups. A collision never lets a large
// foreground wall randomly replace another surface on the next frame.
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    uint key=ReadSurface(PixelOf(id)).key;
    if(!key) return;
    uint base=Bucket(key);
    [unroll] for(uint i=0;i<Ways;i++)
    {
        uint old;
        InterlockedMax(owners[2*(base+i)],key,old);
        if(old==key || !old) break;
        key=min(old,key);
    }
}
