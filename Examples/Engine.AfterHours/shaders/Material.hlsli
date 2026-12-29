#include "Frame.hlsli"
#include "Partition.hlsli"
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/Lighting.hlsli"
Texture2D<float4> paint : register(t2);
Texture2D<float4> bumps : register(t3);
Texture2D<float4> packed : register(t4);
SamplerState wrapMap : register(s5);
Texture2D<float4> field : register(t6);
Texture2D<float4> captures : register(t7);
SamplerState linearClamp : register(s8);

float3 Bump(Surface p,float3 n,float scale)
{
    float3 b=bumps.Sample(wrapMap,p.uv).xyz*2-1;
    float3 x=ddx(p.pos),y=ddy(p.pos);
    float2 u=ddx(p.uv),v=ddy(p.uv);
    float signUV=u.x*v.y-u.y*v.x<0?-1:1;
    float3 t=signUV*(x*v.y-y*u.y);
    float3 s=signUV*(y*u.x-x*v.x);
    t*=rsqrt(max(1e-14,dot(t,t)));
    s*=rsqrt(max(1e-14,dot(s,s)));
    return normalize(max(b.z,.24)*n+scale*(b.x*t+b.y*s));
}

float3 Bounce(float3 p,float3 n,float door)
{
    if(any(p<Origin-.4) || any(p>Origin+Last*.5+.4)) return 0;
    float3 g=clamp(2*(p+.085*n-Origin),0,Last-.001);
    int3 base=int3(g);
    float3 f=g-base;
    int3 face=int3(0,2,4)+int3(n.x<0,n.y<0,n.z<0);
    float3 total=0;
    float sum=0;
    [unroll] for(int i=0;i<8;i++)
    {
        int3 offset=int3(i&1,(i>>1)&1,i>>2);
        int3 k=base+offset;
        float3 delta=Origin+.5*k-p;
        float3 t=lerp(1-f,f,offset);
        float w=t.x*t.y*t.z*saturate(.6+dot(delta,n)*2);
        if(!ClearPath(p,p+delta,door)) w=0;
        int2 uv=int2(k.x+k.z*18,k.y*12);
        float3 axis=abs(delta);
        int j=axis.x>axis.y && axis.x>axis.z?0:axis.y>axis.z?1:2;
        int2 vis=uv+int2(0,4*j+2*(delta[j]>0));
        float mean=field.Load(int3(vis,0)).a;
        float variance=max(.001,field.Load(int3(vis+int2(0,1),0)).r-mean*mean);
        float d=max(0,length(delta)-mean);
        w*=variance/(variance+d*d);
        float3 radiance=0;
        [unroll] for(int l=0;l<3;l++)
            radiance+=field.Load(int3(uv+int2(0,face[l]*2),0)).rgb*n[l]*n[l];
        total+=radiance*w;
        sum+=w;
    }
    return total/max(.03,sum);
}

// Box projection places off-screen features in the room. Keep every
// filter tap inside its own octahedral tile.
float3 Environment(float3 p,float3 r,float rough)
{
    if(p.z< -3.45 || p.x>4.8) return 0;
    uint tile=uint(clamp(round(p.x/3)+1,0,2))+3*uint(clamp(round((p.z+2.25)/3),0,2));
    float3 t=(lerp(float3(-4.5,0,-3.45),float3(4.5,3.65,4.8),step(0,r))-p)/
        (r+float3(abs(r.x)<1e-5,abs(r.y)<1e-5,abs(r.z)<1e-5)*.00001);
    float3 ray=p+r*max(0,min(t.x,min(t.y,t.z)))-ProbeCenter(tile);
    ray/=max(1e-5,dot(abs(ray),1));
    float2 uv=(ray.z<0?OctWrap(ray.xy):ray.xy)*.5+.5;
    float level=clamp(rough*3.6-.41,0,2);
    float2 coord=clamp(uv,.004,.996);
    coord.y=(coord.y+tile+9*min(1,floor(level)))/27;
    return lerp(captures.SampleLevel(linearClamp,coord,0).rgb,
                captures.SampleLevel(linearClamp,coord+float2(0,1./3.),0).rgb,
                level-min(1,floor(level)));
}
