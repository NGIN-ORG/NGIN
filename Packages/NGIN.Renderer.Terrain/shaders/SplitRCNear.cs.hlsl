#include "SurfaceCache.hlsli"
#include "SplitRC.hlsli"

[numthreads(64,1,1)]
void main(uint slot : SV_DispatchThreadID)
{
    uint owner=rcTable[2*slot+1];
    if(owner==RcInvalid) return;
    uint4 original=rcBins[RcReference+slot];
    uint mid=original.w;
    bool complete=mid!=RcInvalid;
    if(complete) complete=rcTable[2*mid+1]!=RcInvalid;
    if(!complete) InterlockedAdd(rcStats[9],1);

    uint at=RcAddress(0,slot);
    float3 sum=0;
    uint debug=RcDebug();
    // Our original rays are cosine distributed. Retain the multiplicity
    // of each direction at this last merge to recover irradiance / pi.
    [unroll] for(uint i=0;i<8;i++)
    {
        uint4 v=rcBins[at+i];
        uint through=v.w>>16;
        uint count=v.w&255u,extra=(v.w>>8)&255u;
        float weight=1-float(extra)/max(1u,count);
        sum+=weight*(debug==45?float3(through,0,0):float3(v.xyz)/RcFixed);
        if(through && complete)
            sum+=(weight*through)*asfloat(rcBins[RcAddress(1,mid)+4*i].xyz);
    }
    float3 result=sum/settings[0].cascade[0].x;
    if(!complete && debug==0) result=asfloat(original.xyz);

    skyView=settings[0].camera;
    SamplePoint s=ReadSurface(PixelOf(uint2(owner&8191,(owner>>13)&8191)));
    RcStore(slot,result,s,complete);
}
