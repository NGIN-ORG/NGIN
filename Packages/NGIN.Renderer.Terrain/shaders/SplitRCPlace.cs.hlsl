#include "SurfaceCache.hlsli"
#define RC_BUILD
#include "SplitRC.hlsli"

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    SamplePoint s=ReadSurface(PixelOf(id));
    if(!s.key || !s.stone) return;
    uint face=RcFace(s.n);
    uint fine=RcFind(0,RcKeyAt(0,s.pos,face));
    // These are rejected candidate samples, not necessarily distinct keys.
    if(fine==RcInvalid) InterlockedAdd(rcStats[3],1);
    [branch] if(RcDebug()!=40)
    {
        uint mid=RcFind(1,RcKeyAt(1,s.pos,face));
        uint farCell=RcFind(2,RcKeyAt(2,s.pos,face));
        if(mid==RcInvalid) InterlockedAdd(rcStats[4],1);
        if(farCell==RcInvalid) InterlockedAdd(rcStats[5],1);
        if(mid!=RcInvalid) InterlockedMin(rcTable[2*mid+1],farCell);
    }
    if(fine!=RcInvalid)
    {
        // Retain a real receiver as close to the world-space centre as
        // possible. 13 bits per grid coordinate cover 16384x16384 output.
        float3 delta=frac(RcGrid(s.pos))-.5;
        uint rank=min(62u,uint(dot(delta,delta)*84));
        uint code=(rank<<26)|(id.y<<13)|id.x;
        InterlockedMin(rcTable[2*fine+1],code);
    }
}
