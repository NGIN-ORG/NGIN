#include "SurfaceCache.hlsli"
#define RC_BUILD
#include "SplitRC.hlsli"

[numthreads(128,1,1)]
void main(uint id : SV_DispatchThreadID)
{
#ifndef RC_EXACT
    // The control overwrites each live receiver in full during tracing.
    // Only the three angular tables need to start with zero accumulators.
    rcBins[id]=0;
    rcBins[id+RcStride]=0;
    rcBins[id+2*RcStride]=0;
#endif
    if(id<RcCells)
    {
        rcTable[2*id]=0;
        rcTable[2*id+1]=RcInvalid;
    }
    if(id<16) rcStats[id]=0;
}
