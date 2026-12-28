#include "SurfaceCache.hlsli"
#include "RayScene.hlsli"

#ifndef PIXEL_REFERENCE
StructuredBuffer<uint> owners : register(t3);
StructuredBuffer<Patch> prior : register(t4);
RWStructuredBuffer<Patch> cache : register(u5);
#endif

float3 LocalLight(float3 p,float3 n)
{
    float3 result=0;
    if(settings[0].strengths.x<=0) return 0;
    [loop] for(uint i=0;i<4;i++)
    {
        Lamp light=settings[0].lights[i];
        float3 d=light.positionRange.xyz-p;
        float len=length(d);
        if(len>=light.positionRange.w || len<.001) continue;
        d/=len;
        float c=dot(d,n);
        float dist=max(.002,len-light.colorRadius.w);
        if(c<=0) continue;
        if(TraceScene(p,d,dist)==Miss)
        {
            float falloff=saturate(1-len*len/(light.positionRange.w*light.positionRange.w));
            result+=c*light.colorRadius.rgb*falloff*falloff/(len*len+.09);
        }
    }
    return result*settings[0].strengths.x;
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
            total+=throughput*albedo*settings[0].strengths.y;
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
        // Cosine-weighted secondary directions absorb the diffuse cosine/pdf.
        float z=sqrt(Random01(seed));
        d=Direction(n,z,6.283185*Random01(seed));
    }
    return min(total,12);
}

#ifndef PIXEL_REFERENCE
[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    uint owner=owners[id];
    Patch value=(Patch)0;
    if(owner==0xffffffffu)
    {
        cache[id]=value;
        return;
    }
    skyView=settings[0].camera;
    SamplePoint s=ReadSurface(PixelOf(uint2(owner&4095,(owner>>12)&4095)));
    uint frame=settings[0].counts.y;
    uint seed=MixBits(s.key+frame*71933u);
    float3 p=s.pos+s.n*.014;
    uint count=settings[0].strengths.z==4 ? 0 : settings[0].counts.z;
    float phase=Random01(seed)*6.283185;
    float offset=Random01(seed);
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
    float3 local=settings[0].strengths.z==2 ? 0 : LocalLight(p,s.n);
    value.r.x+=local.r;
    value.g.x+=local.g;
    value.b.x+=local.b;
    value.key=s.key;
    value.normal=s.n;
    value.originAge=float4(s.pos,1);
    if(frame>0)
    {
        Patch old=prior[id];
        if(old.key==s.key && dot(old.normal,s.n)>.83 &&
           abs(dot(s.n,old.originAge.xyz-s.pos))<.22*s.size)
        {
            value.originAge.w=min(old.originAge.w+1,16);
            float a=rcp(value.originAge.w);
            value.r=lerp(old.r,value.r,a);
            value.g=lerp(old.g,value.g,a);
            value.b=lerp(old.b,value.b,a);
        }
    }
    cache[id]=value;
}
#endif
