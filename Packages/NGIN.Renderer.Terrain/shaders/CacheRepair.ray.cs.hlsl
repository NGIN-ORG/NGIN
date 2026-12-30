// One targeted estimate per half-rate cell at most. The previous
// frame supplies a work mask only. A disocclusion cannot reuse colour.
#define HARDWARE_TRACE
#define PIXEL_REFERENCE
#include "Bounce.hlsli"

Texture2D<float4> previous : register(t3);
RWTexture2D<float4> scratch : register(u8);

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id>=GridExtent())) return;
    if(!(settings[0].tuning.w&32u)) scratch[id]=0;
    uint2 dest=id+uint2(0,GridExtent().y);
    float4 result=0;
    uint mask=0;
    [unroll] for(uint i=0;i<4;i++)
    {
        uint2 q=id*2+uint2(i&1,i>>1);
        if(all(q<Extent()) && previous.Load(int3(min(q,Extent()-1),0)).w<0)
            mask|=1u<<i;
    }
    [branch] if(mask)
    {
        uint sub=firstbitlow(mask);
        SamplePoint s=ReadSurface(id*2+uint2(sub&1,sub>>1));
        if(s.stone && s.key)
        {
            uint seed=MixBits(s.key);
            float phase=6.283185*Random01(seed);
            float offset=Random01(seed);
            float3 sum=0;
            uint paths=min(4u,settings[0].counts.z);
            [loop] for(uint j=0;j<paths;++j)
            {
                float3 d=Direction(s.shading,sqrt((j+offset)/paths),phase+2.399963*j);
                if(dot(d,s.n)>0) sum+=Incident(s.pos+s.n*OriginBias(s),d,seed);
            }
            result=float4(sum/paths,sub+1);
        }
    }
    scratch[dest]=result;
}
