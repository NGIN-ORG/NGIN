// One-bounce 3D split radiance experiment. Level zero sits on visible
// surfaces. Each step covers four times the cell width and quarter-sized
// solid angles. These constants also define the storage budget in Indirect/SplitRC.hpp.
static const uint RcInvalid=0xffffffffu;
static const uint RcWays=8;
static const uint RcCells=65536+16384+4096;
static const uint RcStride=65536*8;
static const uint RcReference=RcStride*3;
static const float RcFixed=1024;
static const float RcScale=8; // cells per metre
static const float2 RcCut=float2(.5,2);

// Keep walls modelled on whole metres off hash cell boundaries. All levels
// share the offset so the parent of a fine cell is still unambiguous.
float3 RcGrid(float3 p)
{
    return p*RcScale+.25;
}

uint RcOffset(uint level)
{
    return level==0?0:level==1?65536:81920;
}

uint RcSize(uint level)
{
    return 65536u>>(level*2);
}

uint RcDirections(uint level)
{
    return 8u<<(level*2);
}

uint RcAddress(uint level,uint slot)
{
    return level*RcStride+(slot-RcOffset(level))*RcDirections(level);
}

// Sign and dominant geometric axis keep opposite faces of a wall separate.
// The key is exact over one 128 x 64 x 128 m tile at the finest spacing.
// This experiment only handles bounded room geometry, not streamed worlds.
uint RcFace(float3 n)
{
    float3 a=abs(n);
    uint axis=a.x>=max(a.y,a.z)?0u:(a.y>=a.z?1u:2u);
    return 1+axis*2+uint(n[axis]<0);
}

uint RcKey(int3 cell,uint face)
{
    uint3 code=uint3(cell)&uint3(1023,511,1023);
    return code.x|(code.y<<10)|(code.z<<19)|(face<<29);
}

uint RcBucket(uint level,uint key)
{
    return RcOffset(level)+(MixBits(key)&(RcSize(level)-RcWays));
}

uint RcKeyAt(uint level,float3 p,uint face)
{
    return RcKey(int3(floor(RcGrid(p)/float(1u<<(2*level)))),face);
}

// Slice a sphere uniformly in cos(theta) and longitude. Place all children
// of one direction in adjacent bins so merging needs no projection.
uint RcDirection(float3 d)
{
    uint x=min(15u,uint((atan2(d.z,d.x)+3.14159265)*(16/6.28318531)));
    uint y=min(7u,uint(saturate(.5*d.y+.5)*8));
    uint nearBin=(x>>2)+4*(y>>2);
    uint midBin=4*nearBin+((x>>1)&1)+(y&2);
    return 4*midBin+(x&1)+2*(y&1);
}

#if defined(RC_BUILD)
RWStructuredBuffer<uint> rcTable : register(u3);
#else
StructuredBuffer<uint> rcTable : register(t3);
#endif
#if defined(RC_RESOLVE)
StructuredBuffer<uint4> rcBins : register(t4);
StructuredBuffer<uint> rcStats : register(t5);
#else
RWStructuredBuffer<uint4> rcBins : register(u4);
RWStructuredBuffer<uint> rcStats : register(u5);
#endif

uint RcFind(uint level,uint key)
{
    uint base=RcBucket(level,key);
    [loop] for(uint i=0;i<RcWays;i++)
    {
        uint stored=rcTable[2*(base+i)];
        if(stored==key) return base+i;
        if(!stored) break;
    }
    return RcInvalid;
}

uint RcDebug()
{
    return uint(settings[0].cascade[7].y);
}

// The unsplit control needs no temporary angular bins. Both methods store
// the same three rows per completed receiver and share the spatial gather.
uint RcReceiver(uint slot)
{
    return RcDebug()==40?slot*3:RcAddress(0,slot);
}

#ifndef RC_RESOLVE
void RcStore(uint slot,float3 radiance,SamplePoint s,bool complete)
{
    uint at=RcReceiver(slot);
    rcBins[at]=asuint(float4(radiance,complete?1:0));
    rcBins[at+1]=asuint(float4(s.pos,1));
    rcBins[at+2]=asuint(float4(s.n,1));
}
#endif
