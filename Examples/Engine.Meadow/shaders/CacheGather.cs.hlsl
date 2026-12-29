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
    if(any(id>=GridExtent())) return;
    uint2 pixel=PixelOf(id);
    SamplePoint s=ReadSurface(pixel);
    uint2 plane=uint2(0,GridExtent().y);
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
        uint own=FindPatch(s.key);
        float cold=0;
        bool adaptive=settings[0].tuning.z!=0;
        bool bilateral=adaptive && s.stone && own!=0xffffffffu;
        float3 luma=float3(.2126,.7152,.0722);
        float center=0,variance=0,confidence=0;
        if(own!=0xffffffffu)
        {
            Patch origin=cache[own];
            if(settings[0].reuse.y) cold=1-saturate((origin.moments.w-4)/16);
            if(bilateral)
            {
                center=dot(origin.response.rgb,luma);
                variance=origin.moments.y/origin.originAge.w;
                confidence=saturate((origin.originAge.w-2)/6);
            }
        }
        // The variance changes continuously. Let it steer temporal weighting,
        // never the discrete neighbor coordinates of a converged patch.
        // Keep the receiver tap. Rotate and stratify the eight surrounding
        // taps per pixel, without adding frame-to-frame sampling noise.
        uint seed=MixBits(id.x+id.y*4096);
        float sn,cs;
        sincos((seed&65535u)*(6.283185/65536),sn,cs);
        [loop] for(int i=0;i<9;++i)
        {
            int2 cell=int2(i%3-1,i/3-1);
            int2 offset=cell*stepSize;
            if(settings[0].reuse.y && i!=4)
            {
                float radius=(.65+.85*((MixBits(seed+i)&255u)/255.))*(1+.5*cold);
                float2 direction=cs*cell+sn*float2(-cell.y,cell.x);
                offset=(int2)round(stepSize*radius*direction);
            }
            uint2 q=(uint2)clamp(int2(pixel)+offset,int2(0,0),int2(Extent())-1);
            uint index=own;
            if(i!=4)
            {
                uint key=ReadSurface(q).key;
                if(!key) continue;
                if(key!=s.key) index=FindPatch(key);
            }
            if(index==0xffffffffu) continue;
            Patch v=cache[index];
            float3 d=(v.originAge.xyz-s.pos)/s.size;
            float error=abs(dot(d,s.n));
            float likeness=1;
            if(adaptive)
            {
                // Check both tangent planes. For wide taps, reject a
                // foreground occluder crossing the screen-space segment.
                error=max(error,.65*abs(dot(d,v.normal)));
                if(i!=4 && stepSize>=5)
                {
                    float nearDepth=.045/max(depthMap.Load(int3((pixel+q)/2,0)),1e-8);
                    if(nearDepth+max(.025,.35*s.size)<min(s.z,dot(v.originAge.xyz-skyView.eyeTime.xyz,skyView.forwardTan.xyz)))
                        continue;
                }
                float4 anchor=float4(1,v.normal);
                float3 raw=float3(dot(v.r,anchor),dot(v.g,anchor),dot(v.b,anchor));
                if(s.stone)
                {
                    // When a bright path is suppressed, attenuate the
                    // directional terms too. A DC-only subtraction leaves a
                    // bright lobe behind when the material normal tilts.
                    float3 power=min(1,(v.response.rgb+.0005)/max(.0005,raw+.0005));
                    v.r*=power.r; v.g*=power.g; v.b*=power.b;
                    raw*=power;
                }
                float3 correction=v.response.rgb-raw;
                v.r.x=max(0,v.r.x+correction.r);
                v.g.x=max(0,v.g.x+correction.g);
                v.b.x=max(0,v.b.x+correction.b);
                if(bilateral && index!=own)
                {
                    // Test the difference against uncertainty in both
                    // means. Relax the range test while filling cold bins.
                    float y=dot(v.response.rgb,luma);
                    float epsilon=.003+.18*min(center,y);
                    float range=epsilon*epsilon+4*(variance+v.moments.y/v.originAge.w);
                    float delta=y-center;
                    likeness=lerp(1,range/(range+delta*delta),confidence);
                }
            }
            float w=likeness*saturate(1-error*3.1)*saturate((dot(s.n,v.normal)-.61)*2.57)*rcp(1+dot(d,d)*lerp(.58,.14,cold));
            if(settings[0].reuse.y)
            {
                // A just-revealed patch has only a handful of paths. Let
                // compatible, converged neighbors contribute while it fills.
                w*=lerp(.4,1,saturate(v.moments.w/20));
            }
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
