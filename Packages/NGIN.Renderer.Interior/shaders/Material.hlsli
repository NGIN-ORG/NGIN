#include "Frame.hlsli"
#include "../../NGIN.Renderer.Lighting/shaders/Reflection.hlsli"
#include "Partition.hlsli"
#include "../../NGIN.Renderer.Lighting/shaders/Lighting.hlsli"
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

#include "Bounce.hlsli"

// Box projection places off-screen features in the room. Keep every
// filter tap inside its own octahedral tile.
float3 Environment(float3 p,float3 r,float rough,bool lab)
{
    if(partitionPlane.z>0 && p.z<partitionPlane.x) return 0;
    uint tile=uint(clamp(round(p.x/3)+1,0,2))+3*uint(clamp(round((p.z+2.25)/3),0,2));
    if(lab) tile=uint(clamp(round(p.x)+1,0,2))+3*uint(clamp(round(p.z)+1,0,2));
    float3 boxLo=lab?float3(-2,0,-2):float3(-4.5,0,partitionPlane.z>0?partitionPlane.x:-7);
    float3 boxHi=lab?float3(2,3.5,2):float3(4.5,3.65,4.8);
    return NgEnvironment(captures,linearClamp,p,r,rough,boxLo,boxHi,ProbeCenter(tile,lab),tile,9);
}
