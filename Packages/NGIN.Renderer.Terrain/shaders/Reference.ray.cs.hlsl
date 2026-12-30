// Slow still-frame control. Same geometry and incident light evaluator as
// the cache, but sample every receiver independently with cosine weighting.
// No SH projection, patch sharing, temporal history or spatial denoising.
#define HARDWARE_TRACE
#define PIXEL_REFERENCE
#include "Bounce.hlsli"

RWTexture2D<float4> result : register(u8);

[numthreads(8,8,1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(pixel>=Extent())) return;
    SamplePoint s=ReadSurface(pixel);
    if(!s.key)
    {
        result[pixel]=0;
        return;
    }
    float3 pos=s.pos+s.n*OriginBias(s);
    uint seed=MixBits(pixel.x+pixel.y*Extent().x);
    float phase=6.283185*Random01(seed);
    float offset=Random01(seed);
    uint scramble=seed;
    float3 sum=0;
    [loop] for(uint i=0;i<128;i++)
    {
        float3 d=Direction(s.shading,sqrt((i+offset)/128),phase+2.399963*i);
        bool back=s.crown && ThroughLeaf(i+scramble,settings[0].cascade[7].w);
        float3 light=0;
        if(!s.stone || dot(d,s.n)>0)
            light=Incident(back?s.pos-s.n*OriginBias(s):pos,back?-d:d,seed);
        sum+=back?light*LeafTint:light;
    }
    float share=IndirectShare(normalMap.Load(int3(pixel,0)).w);
    float3 direct=(settings[0].tuning.w&64u)?0:LocalLight(pos,s.shading);
    result[pixel]=float4(sum*(share/128)+direct,s.z);
}
