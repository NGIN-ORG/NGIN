#include "SurfaceCache.hlsli"
RWStructuredBuffer<uint> owners : register(u3);

// Keep the four largest distinct keys in descending order. This bounded
// insertion commutes across workgroups. A collision never lets a large
// foreground wall randomly replace another surface on the next frame.
void InsertKey(uint key)
{
    uint base=Bucket(key);
    [unroll] for(uint i=0;i<Ways;i++)
    {
        uint old;
        InterlockedMax(owners[2*(base+i)],key,old);
        if(old==key || !old) break;
        key=min(old,key);
    }
}

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    SamplePoint s=ReadSurface(PixelOf(id));
    if(!s.key) return;
    InsertKey(s.key);
    if(s.parentWeight>0) InsertKey(ParentPatch(s).key);
}
