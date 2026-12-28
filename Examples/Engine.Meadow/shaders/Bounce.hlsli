#include "SurfaceCache.hlsli"
#include "RayScene.hlsli"

#ifndef PIXEL_REFERENCE
#include "Secondary.hlsli"
StructuredBuffer<uint> owners : register(t3);
StructuredBuffer<Patch> prior : register(t4);
RWStructuredBuffer<Patch> cache : register(u5);
StructuredBuffer<Secondary> hits : register(t8);
RWStructuredBuffer<uint> winners : register(u9);
RWStructuredBuffer<Secondary> proposals : register(u10);
static Secondary proposal;
#endif

float3 LocalLight(float3 p,float3 n)
{
    float3 result=0;
    bool spheres=settings[0].jitter.w!=0;
    float strength=spheres ? settings[0].strengths.y : settings[0].strengths.x;
    if(strength<=0) return 0;
    [loop] for(uint i=0;i<4;i++)
    {
        Lamp light=settings[0].lights[i];
        float3 d=light.positionRange.xyz-p;
        float len=length(d);
        if((!spheres && len>=light.positionRange.w) || len<.001) continue;
        d/=len;
        float c=dot(d,n);
        float dist=max(.002,len-light.colorRadius.w);
        if(c<=0) continue;
        if(TraceScene(p,d,dist)==Miss)
        {
            if(spheres)
            {
                // Projected solid angle / pi for a sphere wholly above the
                // horizon. Approximate visibility with one ray to its near face.
                float sine=saturate(light.colorRadius.w/len);
                result+=c*light.colorRadius.rgb*sine*sine;
            }
            else
            {
                float falloff=saturate(1-len*len/(light.positionRange.w*light.positionRange.w));
                result+=c*light.colorRadius.rgb*falloff*falloff/(len*len+.09);
            }
        }
    }
    return result*strength;
}

float3 Direction(float3 n,float z,float phi)
{
    float3 tangent=normalize(cross(abs(n.y)>.9?float3(0,0,1):float3(0,1,0),n));
    return z*n+sqrt(saturate(1-z*z))*(cos(phi)*tangent+sin(phi)*cross(n,tangent));
}

float Random01(inout uint seed)
{
    seed=MixBits(seed+0x9e3779b9u);
    return float(seed>>8)/16777216;
}

// No screen-space fallback for occluded hits. Secondary rays see the same
// triangle materials behind the viewer as they do in the camera frustum.
float3 Incident(float3 p,float3 d,inout uint seed)
{
    float3 total=0,throughput=1;
#ifndef PIXEL_REFERENCE
    float3 hitPos=0,hitNormal=0,firstDiffuse=1,firstLight=0;
    bool record=false;
#endif
    [loop] for(uint bounce=0;bounce<settings[0].counts.w;++bounce)
    {
        float lengthLeft=55;
        uint hit=TraceScene(p,d,lengthLeft);
        if(hit==Miss)
        {
            total+=throughput*AmbientSky()*lerp(float3(.29,.26,.18),1,smoothstep(-.4,.42,d.y));
            break;
        }
        Triangle t=triangles[hit];
        float3 albedo=float3(t.red,t.green,t.blue);
        if(t.emissive>0)
        {
            // Sphere emitters were integrated explicitly at the last vertex.
            if(!settings[0].jitter.w) total+=throughput*albedo*settings[0].strengths.y;
            break;
        }
        float3 n=dot(t.n,d)<0?t.n:-t.n;
        p+=d*lengthLeft+n*.004;
        throughput*=clamp(albedo,0,.92);
        float3 lighting=LocalLight(p,n);
        float sunDistance=60;
        if(dot(n,Sun)>0 && TraceScene(p,Sun,sunDistance)==Miss)
            lighting+=saturate(dot(n,Sun))*SunlightColor()*(1-.57*Overcast());
        total+=throughput*lighting;
#ifndef PIXEL_REFERENCE
        if(bounce==0 && settings[0].reuse.x)
        {
            // Secondary surfaces have no pixel or screen-depth requirement.
            // Factor out the first vertex to retain an independent estimate
            // of the cosine-weighted continuation, even on black materials.
            hitPos=p;
            hitNormal=n;
            firstDiffuse=throughput;
            firstLight=total;
            total=0;
            throughput=1;
            record=true;
        }
#endif
        // Cosine-weighted secondary directions absorb the diffuse cosine/pdf.
        float z=sqrt(Random01(seed));
        d=Direction(n,z,6.283185*Random01(seed));
    }
#ifndef PIXEL_REFERENCE
    if(record)
    {
        uint key=SecondaryKey(hitPos,hitNormal);
        // Publish only fresh paths so cached energy cannot feed itself.
        // One proposal per active receiver bounds memory and contention.
        if(!proposal.key)
        {
            proposal.key=key;
            proposal.pos=hitPos;
            proposal.normal=hitNormal;
            proposal.incoming=min(total,12);
            proposal.age=1;
        }
        if(settings[0].counts.y && !settings[0].reuse.z)
        {
            Secondary old=hits[key & (settings[0].reuse.x-1)];
            if(Compatible(old,key,hitPos,hitNormal))
            {
                float confidence=min(.8,old.age/(old.age+2.0))*(1-old.idle/25.0);
                total=lerp(total,old.incoming,confidence);
            }
        }
        total=firstLight+firstDiffuse*total;
    }
#endif
    return min(total,12);
}

#ifndef PIXEL_REFERENCE
Patch History(SamplePoint s)
{
    // A newly visible key can displace an existing one within its
    // bucket. Match by identity, not by the previous physical slot.
    uint slot=Bucket(s.key);
    [unroll] for(uint j=0;j<Ways;++j)
    {
        if(prior[slot+j].key!=s.key) continue;
        Patch old=prior[slot+j];
        float3 delta=old.originAge.xyz-s.pos;
        if(dot(old.normal,s.n)<.83 || dot(delta,delta)>3*s.size*s.size ||
           abs(dot(old.normal,delta))>.30*s.size) break;
        return old;
    }
    return (Patch)0;
}

[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    uint owner=owners[2*id+1];
    Patch value=(Patch)0;
    if(owner==0xffffffffu)
    {
        // Preserve briefly occluded surfaces in spare slots. Never copy a
        // duplicate if the key moved within its bucket this frame.
        if(settings[0].counts.y && prior[id].key && prior[id].moments.z<12)
        {
            Patch old=prior[id];
            bool visible=false;
            [unroll] for(uint j=0;j<Ways;++j)
                visible|=owners[2*((id & ~(Ways-1))+j)]==old.key;
            if(!visible)
            {
                value=old;
                value.moments.z+=1;
            }
        }
        cache[id]=value;
        return;
    }
    skyView=settings[0].camera;
    SamplePoint s=ReadSurface(PixelOf(uint2(owner&4095,(owner>>12)&4095)));
    uint frame=settings[0].counts.y;
    uint seed=MixBits(s.key+frame*71933u);
    float3 p=s.pos+s.n*.014;
    uint count=settings[0].strengths.z==4 ? 0 : settings[0].counts.z;
    Patch old=(Patch)0;
    if(frame>0) old=History(s);
    if(count && old.originAge.w<2 && settings[0].reuse.w)
        count=settings[0].reuse.w;
    proposal=(Secondary)0;
    // A shifted low-discrepancy sequence spans successive frames. Keep
    // the secondary scattering RNG independent from the primary rotation.
    uint scramble=MixBits(s.key);
    float phase=frac(Random01(scramble)+.75487766*(frame%4096))*6.283185;
    float offset=frac(Random01(scramble)+.56984029*(frame%4096));
    [loop] for(uint i=0;i<count;++i)
    {
        float3 d=Direction(s.n,(i+offset)/count,phase+i*2.399963);
        float3 light=Incident(p,d,seed);
        // Uniform hemisphere, cosine convolution in the first two SH bands.
        float4 basis=float4(.5,d)/count;
        value.r+=basis*light.r;
        value.g+=basis*light.g;
        value.b+=basis*light.b;
    }
    if(proposal.key)
    {
        proposals[id]=proposal;
        // 19 bits cover the largest legal patch pool. Reserve all-ones
        // for an empty slot and break random rank ties by receiver index.
        uint rank=MixBits(id+frame*71933u)&0xfff00000u;
        InterlockedMin(winners[proposal.key & (settings[0].reuse.x-1)],rank|id);
    }
    float3 local=settings[0].strengths.z==2 && !settings[0].jitter.w ? 0 : LocalLight(p,s.n);
    value.r.x+=local.r;
    value.g.x+=local.g;
    value.b.x+=local.b;
    value.key=s.key;
    value.normal=s.n;
    value.originAge=float4(s.pos,1);
    float luminance=dot(float3(value.r.x,value.g.x,value.b.x),float3(.2126,.7152,.0722));
    value.moments=float4(luminance,0,0,count ? min(20u,count) : 20u);
    if(old.key)
    {
        value.moments.w=min(20,old.moments.w+count);
        float diff=luminance-old.moments.x;
        float rate=rcp(min(24,old.originAge.w+1));
        float variance=(1-rate)*(old.moments.y+rate*diff*diff);
        value.moments.xy=float2(old.moments.x+rate*diff,variance);
        // Noisy patches benefit from longer integration. Bound isolated
        // bright paths after enough samples establish a local variance.
        float sigma=sqrt(max(0,variance));
        float limit=old.moments.x+3*sigma+.02;
        if(old.originAge.w>=8 && luminance>limit)
        {
            float energy=limit/max(.0001,luminance);
            value.r*=energy; value.g*=energy; value.b*=energy;
        }
        float history=min(settings[0].jitter.z,lerp(32,96,saturate(sigma/(.02+old.moments.x))));
        // A reappearing surface should respond quickly if lighting
        // changed while it was hidden, even if the old estimate was stable.
        if(old.moments.z>0) history=min(history,8);
        value.originAge.w=min(old.originAge.w+1,history);
        float a=rcp(value.originAge.w);
        value.r=lerp(old.r,value.r,a);
        value.g=lerp(old.g,value.g,a);
        value.b=lerp(old.b,value.b,a);
        // Trace from a real sample, but reconstruct around its running
        // centroid so that a new winner cannot move the whole kernel.
        value.originAge.xyz=lerp(old.originAge.xyz,s.pos,a);
        value.normal=normalize(lerp(old.normal,s.n,a));
    }
    cache[id]=value;
}
#endif
