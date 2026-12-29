#include "SurfaceCache.hlsli"
#define RC_RESOLVE
#include "SplitRC.hlsli"

RWTexture2D<float4> outputGI : register(u8);

float3 Resolve(SamplePoint s,uint2 pixel)
{
    if(!s.stone || !s.key) return 0;
    uint debug=RcDebug();
    if(debug==47) return float3(rcStats[0],rcStats[1],rcStats[2])/float3(RcSize(0),RcSize(1),RcSize(2));
    uint face=RcFace(s.n);
    uint axis=(face-1)/2;
    uint u=(axis+1)%3,v=(axis+2)%3;
    float3 pos=RcGrid(s.pos);
    int3 base=int3(floor(pos));
    float3 rel=frac(pos)-.5;
    float3 sum=0;
    float weight=0;
    bool present=false,complete=false;
    // A tangent-plane bilinear gather of nearby cells. Reject a neighbour
    // on a different surface even if its key falls in the same face class.
    [loop] for(uint i=0;i<4;i++)
    {
        int3 cell=base;
        if(i&1) cell[u]+=rel[u]<0?-1:1;
        if(i&2) cell[v]+=rel[v]<0?-1:1;
        if(i)
        {
            float2 d=float2(cell[u],cell[v])+.5-float2(pos[u],pos[v]);
            cell[axis]=int(floor(pos[axis]-dot(d,float2(s.n[u],s.n[v]))/s.n[axis]));
        }
        uint key=RcKey(cell,face);
        uint slot=RcFind(0,key);
        if(debug==46) return slot==RcInvalid?float3(1,0,0):float3((MixBits(key)>>uint3(0,8,16))&255u)/255.;
        if(slot==RcInvalid) continue;
        uint at=RcReceiver(slot);
        float4 value=asfloat(rcBins[at]);
        float3 delta=RcGrid(asfloat(rcBins[at+1].xyz))-pos;
        float3 n=asfloat(rcBins[at+2].xyz);
        float error=max(abs(dot(s.n,delta)),abs(dot(n,delta)));
        float w=smoothstep(.72,.98,dot(s.n,n))*(1-smoothstep(.08,.4,error));
        if(i==0)
        {
            present=true;
            complete=value.w>0;
        }
        w*=(i&1?abs(rel[u]):1-abs(rel[u]))*(i&2?abs(rel[v]):1-abs(rel[v]));
        sum+=value.rgb*w;
        weight+=w;
    }
    if(debug==44)
    {
        if(!present || weight<=0) return float3(1,0,0);
        return complete?float3(0,1,0):float3(1,.5,0);
    }
    // At distance a single pixel may span several world cells. In that case
    // use its coarse sampling tile only if the stored sample is coplanar.
    // Leave the coverage view uncompensated so holes are still visible.
    [branch] if(weight<1e-6)
    {
        // A fold can share a cell with another plane. If the owner lies on
        // that other plane, look along the receiver plane on both sides.
        // Never fill unsupported pixels by averaging across a discontinuity.
        int2 tile=int2(pixel>>GridShift());
        [loop] for(int i=-1;i<9;i++)
        {
            if(i==4) continue;
            int2 q=tile+(i<0 ? 0 : int2(i%3-1,i/3-1));
            if(any(q<0) || any(q>=int2(GridExtent()))) continue;
            SamplePoint coarse=ReadSurface(PixelOf(q));
            if(!coarse.stone || !coarse.key || RcFace(coarse.n)!=face) continue;
            uint slot=RcFind(0,RcKeyAt(0,coarse.pos,face));
            if(slot==RcInvalid) continue;
            uint at=RcReceiver(slot);
            float3 delta=asfloat(rcBins[at+1].xyz)-s.pos;
            float3 n=asfloat(rcBins[at+2].xyz);
            if(dot(n,s.n)<.9 || max(abs(dot(n,delta)),abs(dot(s.n,delta)))>.035) continue;
            return asfloat(rcBins[at].xyz);
        }
        // A fold may span many pixels in a close shot. Try the surrounding
        // cells in the tangent plane when no local raster sample can help.
        [loop] for(int j=0;j<9;j++)
        {
            if(j==4) continue;
            int3 cell=base;
            cell[u]+=j%3-1;
            cell[v]+=j/3-1;
            float2 d=float2(cell[u],cell[v])+.5-float2(pos[u],pos[v]);
            cell[axis]=int(floor(pos[axis]-dot(d,float2(s.n[u],s.n[v]))/s.n[axis]));
            uint slot=RcFind(0,RcKey(cell,face));
            if(slot==RcInvalid) continue;
            uint at=RcReceiver(slot);
            float3 delta=asfloat(rcBins[at+1].xyz)-s.pos;
            float3 n=asfloat(rcBins[at+2].xyz);
            if(dot(n,s.n)<.94 || max(abs(dot(n,delta)),abs(dot(s.n,delta)))>.018) continue;
            float w=rcp(.001+dot(delta,delta));
            sum+=asfloat(rcBins[at].xyz)*w;
            weight+=w;
        }
    }
    return sum/max(weight,1e-6);
}

[numthreads(8,8,1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(pixel>=Extent())) return;
    outputGI[pixel]=float4(Resolve(ReadSurface(pixel),pixel),1);
}
