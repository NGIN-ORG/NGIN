#include "SurfaceCache.hlsli"
StructuredBuffer<Patch> cache : register(t3);
RWTexture2D<float4> irradiance : register(u4);

uint FindPatch(uint key)
{
    uint base=Bucket(key);
    [unroll] for(uint j=0;j<Ways;j++)
    {
        if(cache[base+j].key==key) return base+j;
    }
    return 0xffffffffu;
}

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id*2>=Extent())) return;
    uint2 pixel=PixelOf(id);
    SamplePoint s=ReadSurface(pixel);
    uint2 plane=uint2(0,(Extent().y+1)/2);
    if(settings[0].strengths.z==3)
    {
        uint h=MixBits(s.key);
        float3 color=float3(h&255,(h>>8)&255,(h>>16)&255)/255;
        irradiance[id]=float4(s.key && FindPatch(s.key)!=0xffffffffu ? color : 0,1);
        return;
    }
    float4 r=0,g=0,b=0;
    float weight=0;
    if(s.key)
    {
        int stepSize=int(clamp(s.size*Extent().y/(s.z*skyView.forwardTan.w*1.35),2,18));
        [loop] for(int y=-1;y<=1;++y)
        [loop] for(int x=-1;x<=1;++x)
        {
            uint2 q=(uint2)clamp(int2(pixel)+int2(x,y)*stepSize,int2(0,0),int2(Extent())-1);
            uint key=ReadSurface(q).key;
            if(!key) continue;
            uint index=FindPatch(key);
            if(index==0xffffffffu) continue;
            Patch v=cache[index];
            float3 d=(v.originAge.xyz-s.pos)/s.size;
            float error=abs(dot(d,s.n));
            float w=saturate(1-error*3.1)*saturate((dot(s.n,v.normal)-.61)*2.57)*rcp(1+dot(d,d)*.58);
            r+=w*v.r; g+=w*v.g; b+=w*v.b;
            weight+=w;
        }
    }
    float scale=rcp(max(.0001,weight));
    // The DC term is non-negative. A negative flag marks a missing estimate.
    irradiance[id]=weight>.0001?r*scale:float4(-1,0,0,0);
    irradiance[id+plane]=g*scale;
    irradiance[id+plane*2]=b*scale;
}
