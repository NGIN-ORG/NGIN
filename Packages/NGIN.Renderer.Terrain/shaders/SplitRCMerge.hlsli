#include "SurfaceCache.hlsli"
#include "SplitRC.hlsli"

// One invocation owns four adjacent child directions. Write the merged
// float4 into the first of those four slots, after consuming all four.
// The next dispatch samples that direction with a stride of four.
[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    const uint groups=RcDirections(RC_LEVEL)/4;
    uint slot=RcOffset(RC_LEVEL)+id/groups;
    if(!rcTable[2*slot]) return;
    uint group=id%groups;
    if(!group) InterlockedAdd(rcStats[RC_LEVEL],1);
    uint at=RcAddress(RC_LEVEL,slot)+group*4;
    float3 sum=0;
    uint valid=0;
    [unroll] for(uint j=0;j<4;j++)
    {
        uint4 v=rcBins[at+j];
#if RC_LEVEL == 2
        uint count=v.w;
#else
        uint count=v.w&65535u;
#endif
        if(!count) continue;
        float3 radiance=float3(v.xyz)/(RcFixed*count);
#if RC_LEVEL == 1
        // Premultiplied local light plus the fraction of unblocked paths
        // times the merged, finer angular estimate in the outer interval.
        float transmission=float(v.w>>16)/count;
        if(RcDebug()==45) radiance=float3(0,transmission,0);
        uint parent=rcTable[2*slot+1];
        if(parent!=RcInvalid && transmission>0)
            radiance+=transmission*asfloat(rcBins[RcAddress(2,parent)+(4*group+j)*4].xyz);
#endif
        sum+=radiance;
        ++valid;
    }
    // Directions cover equal solid angles. Missing bins carry no evidence,
    // whereas a black occluder is a valid observation with zero light.
    rcBins[at]=asuint(float4(sum/max(1u,valid),valid));
}
