#define PIXEL_REFERENCE
// Receiver position bias is applied separately. A 1 mm TMin misses
// adjacent walls when a visible point is less than a millimetre away.
#define NGIN_TRACE_MIN .00001
#include "Bounce.hlsli"
#include "SplitRC.hlsli"

// Fixed-point addition makes collecting rays from several cells independent
// of thread order on both APIs. The high half of W counts unblocked samples.
// The 64-path ceiling and the 4x4x4 children per spatial step bound the
// middle count at 4096. Far counts use a whole word (sky is terminal).
void Deposit(uint at,float3 light,bool through)
{
    if(!through)
    {
        uint3 q=uint3(round(light*RcFixed));
        InterlockedAdd(rcBins[at].x,q.x);
        InterlockedAdd(rcBins[at].y,q.y);
        InterlockedAdd(rcBins[at].z,q.z);
    }
    InterlockedAdd(rcBins[at].w,through?65537u:1u);
}

[numthreads(64,1,1)]
void main(uint slot : SV_DispatchThreadID)
{
    uint key=rcTable[2*slot];
    uint owner=rcTable[2*slot+1];
    if(!key || owner==RcInvalid) return;
    skyView=settings[0].camera;
    SamplePoint s=ReadSurface(PixelOf(uint2(owner&8191,(owner>>13)&8191)));
#ifndef RC_EXACT
    uint mid=RcFind(1,RcKeyAt(1,s.pos,RcFace(s.n)));
    uint farCell=RcInvalid;
    if(mid!=RcInvalid) farCell=rcTable[2*mid+1];
#endif
    uint count=uint(settings[0].cascade[0].x);
    uint debug=RcDebug();
    uint seed=MixBits(key);
    float phase=6.28318531*Random01(seed);
    // At vanishing cosine even an axis-aligned wall can self-intersect
    // after 7/6-bit octahedral normal quantisation. Keep the grazing sample
    // inside its stratum, beyond ~1.8 degrees of normal uncertainty.
    float offset=Random01(seed);
    float3 origin=s.pos+s.n*OriginBias(s);
    float3 direct=0;
    uint reachesMid=0,reachesFar=0,terminal=0;
    uint blocked=0,openBins=0;
    // The projected distributions and cut points are independent of frame
    // number. A hit terminates the path even when its radiance is black.
    [loop] for(uint i=0;i<count;i++)
    {
        float3 d=Direction(s.shading,sqrt(max(.001,(i+offset)/count)),phase+2.39996323*i);
        float distance=0,backface=0;
        float3 light=0;
        if(dot(d,s.n)>0) light=Incident(origin,d,seed,distance,backface);
        direct+=light;
        uint hit=uint(distance>=RcCut.x)+uint(distance>=RcCut.y);
#ifdef RC_EXACT
        // Audit ray reach even when the sharing path is disabled.
        reachesMid+=uint(hit>0);
        reachesFar+=uint(hit>1);
#else
        uint bin=RcDirection(d);
        uint bit=1u<<(bin>>4);
        if(hit==0) blocked|=bit;
        else openBins|=bit;
        terminal+=uint(hit==0 || (hit==1 && mid!=RcInvalid) || (hit==2 && farCell!=RcInvalid));
        if(debug>=41 && debug<=43 && hit!=debug-41) light=0;
        Deposit(RcAddress(0,slot)+(bin>>4),light,hit>0);
        if(hit>0 && mid!=RcInvalid)
        {
            ++reachesMid;
            Deposit(RcAddress(1,mid)+(bin>>2),light,hit>1);
            if(hit>1 && farCell!=RcInvalid)
            {
                ++reachesFar;
                // The terminal interval includes sky, with the original
                // miss distance of 55 m available for transmission display.
                if(debug==45) light=float3(0,0,distance>=55?1:0);
                Deposit(RcAddress(2,farCell)+bin,light,false);
            }
        }
#endif
    }
#ifdef RC_EXACT
    RcStore(slot,direct/count,s,true);
#else
    // Refine only ambiguous octants. A near miss in such a bin always
    // has an original ray reaching the middle interval. The short rays
    // cannot create new far samples or change the weight of an octant.
    uint mixed=blocked&openBins;
    if(settings[0].cascade[0].y && mixed && farCell!=RcInvalid)
    {
        uint extra=0,hitsNear=0;
        [loop] for(uint j=0;j<count;++j)
        {
            float cosine=sqrt(max(.001,(j+frac(offset+.5))/count));
            float3 d=Direction(s.shading,cosine,phase+2.39996323*j+1.19998162);
            uint bin=RcDirection(d)>>4;
            if(!(mixed&(1u<<bin)) || dot(d,s.n)<=0) continue;
            float depth,backface;
            float3 light=IncidentRange(origin,d,seed,depth,backface,RcCut.x);
            uint at=RcAddress(0,slot)+bin;
            Deposit(at,light,depth>=RcCut.x);
            // Low byte counts all samples (<=128). The next byte counts
            // extra samples (<=64), high half counts open rays.
            InterlockedAdd(rcBins[at].w,256u);
            ++extra;
            hitsNear+=uint(depth<RcCut.x);
        }
        InterlockedAdd(rcStats[11],extra);
        InterlockedAdd(rcStats[12],hitsNear);
    }
    // Preserve the unsplit estimate as a fallback on parent overflow.
    rcBins[RcReference+slot]=uint4(asuint(direct/count),mid);
    InterlockedAdd(rcStats[10],terminal);
#endif
    InterlockedAdd(rcStats[0],1);
    InterlockedAdd(rcStats[6],count);
    InterlockedAdd(rcStats[7],reachesMid);
    InterlockedAdd(rcStats[8],reachesFar);
}
