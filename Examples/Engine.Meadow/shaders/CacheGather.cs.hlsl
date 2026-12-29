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

// Interpolate only the displayed estimate. Neither patch feeds the other
// on the next update. A bucket collision must leave the surviving estimate
// usable, and a coarse patch on another plane cannot donate light.
Patch DisplayPatch(SamplePoint s,uint index)
{
    Patch v=(Patch)0;
    if(index!=0xffffffffu) v=cache[index];
    if(s.parentWeight<=0) return v;
    uint parent=FindPatch(ParentPatch(s).key);
    if(parent==0xffffffffu) return v;
    Patch p=cache[parent];
    if(p.moments.z>0 || dot(p.normal,s.n)<.97 ||
       SurfacePlaneError((p.originAge.xyz-s.pos)/.16,s.n,p.normal)>.12) return v;
    if(!v.key) return p;
    float t=s.parentWeight;
    // Let a mature estimate carry the first few samples of a newly
    // exposed neighbour. Keep both ends of the transition exact.
    float a=lerp(.2,1,saturate(v.originAge.w/6));
    float b=lerp(.2,1,saturate(p.originAge.w/6));
    t=t*b/lerp(a,b,t);
    v.r=lerp(v.r,p.r,t);
    v.g=lerp(v.g,p.g,t);
    v.b=lerp(v.b,p.b,t);
    v.originAge=lerp(v.originAge,p.originAge,t);
    v.normal=normalize(lerp(v.normal,p.normal,t));
    v.moments=lerp(v.moments,p.moments,t);
    v.response=lerp(v.response,p.response,t);
    return v;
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
        float size=s.size*(1+s.parentWeight);
        float stepSize=clamp(size*Extent().y/(s.z*skyView.forwardTan.w*1.35),2,18);
        if(!(uint(settings[0].displacement.w)&8u)) stepSize=floor(stepSize);
        uint own=FindPatch(s.key);
        Patch origin=DisplayPatch(s,own);
        float cold=0;
        bool adaptive=settings[0].tuning.z!=0;
        bool bilateral=adaptive && s.stone && origin.key!=0;
        float3 luma=float3(.2126,.7152,.0722);
        float center=0,variance=0,confidence=0;
        if(origin.key)
        {
            if(settings[0].reuse.y) cold=1-saturate((origin.moments.w-4)/16);
            if(bilateral)
            {
                center=dot(origin.response.rgb,luma);
                variance=origin.moments.y/origin.originAge.w;
                confidence=saturate((origin.originAge.w-2)/6);
            }
        }
        // When an 8 cm cell covers dozens of pixels the bounded screen
        // kernel keeps finding the same key. Interpolate a 3x3 neighbourhood
        // of centres on the receiver plane. Retain the screen gather
        // for unresolved footprints, mixed detail and grazing projections.
        float projected=.5*s.size*Extent().y/(s.z*skyView.forwardTan.w);
        float3 a=abs(s.n);
        float3 major=a.x>=max(a.y,a.z)?float3(1,0,0):
                     a.y>=a.z?float3(0,1,0):float3(0,0,1);
        float3 axisX=major.yzx,axisY=major.zxy;
        float2 coord=float2(dot(s.pos,axisX),dot(s.pos,axisY))/s.size-.5;
        bool stable=bilateral && (uint(settings[0].displacement.w)&8u);
        float facing=abs(dot(s.n,skyView.forwardTan.xyz));
        float planar=stable ? smoothstep(12,24,projected)*smoothstep(.45,.8,facing)*
                              (1-smoothstep(2.0,2.4,length(s.pos-skyView.eyeTime.xyz))) : 0;
        // The variance changes continuously. Let it steer temporal weighting,
        // never the discrete neighbor coordinates of a converged patch.
        // Keep the receiver tap. Rotate and stratify the eight surrounding
        // taps per pixel, without adding frame-to-frame sampling noise.
        uint seed=MixBits(id.x+id.y*4096);
        float sn,cs;
        sincos((seed&65535u)*(6.283185/65536),sn,cs);
        [loop] for(int i=planar==1?9:0;i<(planar>0?18:9);++i)
        {
            int2 cell=int2(i%3-1,i/3-1);
            int2 offset=cell*int(stepSize);
            float kernel=1-planar;
            if(i>=9)
            {
                int j=i-9;
                // A quadratic B-spline keeps both the value and gradient
                // continuous where the set of four bilinear taps changed.
                float2 delta=float2(j%3-1,j/3-1)+.5-frac(coord+.5);
                float2 outer=1.5-abs(delta);
                float2 inner=max(0,outer-1);
                float2 area=.5*(outer*outer-3*inner*inner);
                kernel=planar*area.x*area.y;
                float3 d=axisX*delta.x+axisY*delta.y;
                float3 ray=s.pos-skyView.eyeTime.xyz+s.size*(d-major*(dot(s.n,d)/dot(s.n,major)));
                float z=dot(ray,skyView.forwardTan.xyz);
                if(z<=.045) continue;
                float2 uv=float2(dot(ray,skyView.rightAspect.xyz),-dot(ray,skyView.upDebug.xyz));
                int2 dest=int2(floor(.5*Extent()+uv*(.5*Extent().y/(z*skyView.forwardTan.w))));
                offset=dest-int2(pixel);
                // Always retain the actual receiver for its own cell, even
                // if the centre is outside the viewport or behind an edge.
                if(j==4) offset=0;
                else if(any(dest<0) || any(dest>=int2(Extent()))) continue;
            }
            else if(settings[0].reuse.y && i!=4)
            {
                float radius=(.65+.85*((MixBits(seed+i)&255u)/255.))*(1+.5*cold);
                float2 direction=cs*cell+sn*float2(-cell.y,cell.x);
                offset=(int2)round(stepSize*radius*direction);
            }
            uint2 q=(uint2)clamp(int2(pixel)+offset,int2(0,0),int2(Extent())-1);
            Patch v=origin;
            if(any(offset!=0))
            {
                SamplePoint tap=ReadSurface(q);
                if(!tap.key || (i>=9 && (!tap.stone || dot(tap.n,s.n)<.97))) continue;
                if(tap.key!=s.key) v=DisplayPatch(tap,FindPatch(tap.key));
            }
            if(!v.key) continue;
            float3 d=(v.originAge.xyz-s.pos)/size;
            float error=abs(dot(d,s.n));
            float likeness=1;
            if(adaptive)
            {
                // Check both tangent planes. For wide taps, reject a
                // foreground occluder crossing the screen-space segment.
                error=SurfacePlaneError(d,s.n,v.normal);
                if(i!=4 && stepSize>=5)
                {
                    float nearDepth=.045/max(depthMap.Load(int3((pixel+q)/2,0)),1e-8);
                    if(nearDepth+max(.025,.35*size)<min(s.z,dot(v.originAge.xyz-skyView.eyeTime.xyz,skyView.forwardTan.xyz)))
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
                if(bilateral && v.key!=origin.key && i<9)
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
            // The screen kernel has several contributing taps per point.
            // The planar weights already sum to one.
            float w=kernel*SurfacePatchWeight(error,dot(s.n,v.normal));
            w*=i>=9 ? 4 : likeness*rcp(1+dot(d,d)*lerp(.58,.14,cold));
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
