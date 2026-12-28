#include "SurfaceCache.hlsli"
StructuredBuffer<Patch> cache : register(t3);
RWTexture2D<float4> irradiance : register(u4);

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    skyView=settings[0].camera;
    if(any(id*2>=Extent())) return;
    uint2 pixel=PixelOf(id);
    SamplePoint s=ReadSurface(pixel);
    if(!s.key)
    {
        irradiance[id]=0;
        return;
    }
    uint mode=(uint)settings[0].strengths.z;
    if(mode==3)
    {
        uint h=MixBits(s.key);
        float3 color=float3(h&255,(h>>8)&255,(h>>16)&255)/255;
        irradiance[id]=float4(cache[SlotFor(s.key)].key==s.key?color:0,s.z);
        return;
    }
    float3 sum=0;
    float weight=0;
    // Resolve only compatible winners. Different surfaces may share a hash
    // slot, but neither a hash collision nor a thin wall should borrow light.
    [unroll] for(int y=-1;y<=1;++y)
    [unroll] for(int x=-1;x<=1;++x)
    {
        int stepSize=int(clamp(s.size*Extent().y/(s.z*skyView.forwardTan.w*.95),3,18));
        uint2 q=(uint2)clamp(int2(pixel)+int2(x,y)*stepSize,int2(0,0),int2(Extent())-1);
        uint key=ReadSurface(q).key;
        Patch v=cache[SlotFor(key)];
        if(v.key==0 || key!=v.key) continue;
        float3 d=(v.originAge.xyz-s.pos)/s.size;
        float error=abs(dot(d,s.n));
        float w=saturate(1-error*3.1)*saturate((dot(s.n,v.normal)-.61)*2.57)*rcp(1+dot(d,d)*.58);
        float4 basis=float4(1,s.n);
        float3 incoming=float3(dot(v.r,basis),dot(v.g,basis),dot(v.b,basis));
        sum+=w*max(incoming,0);
        weight+=w;
    }
    irradiance[id]=float4(weight>.0001?sum/max(weight,.0001):0,weight>.0001?s.z:0);
}
