#define PROBE_PASS
#include "Partition.hlsli"
#include "Frame.hlsli"
RaytracingAccelerationStructure room : register(t0);
struct Hit { float4 normalAndFixture, albedoAndEmission; };
StructuredBuffer<Hit> hits : register(t1);
StructuredBuffer<Camera> view : register(t2);
RWTexture2D<float4> cache : register(u3);
RWTexture2D<float4> specular : register(u4);

bool Blocked(float3 p,float3 d,float len,float lift)
{
    if(!ClearPath(p,p+len*d,lift)) return true;
    RayDesc r={p,.002,d,len};
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(room,RAY_FLAG_NONE,255,r);
    while(q.Proceed()) {}
    return q.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
}
float3 Trace(float3 p,float3 d,out float len,bool reflection)
{
    Camera c=view[0];
    len=12;
    RayDesc r={p,.002,d,len};
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(room,RAY_FLAG_NONE,255,r);
    while(q.Proceed()) {}
    if(q.CommittedStatus()!=COMMITTED_TRIANGLE_HIT) return 0;
    len=q.CommittedRayT();
    if(!ClearPath(p,p+d*max(0,len-.001),c.upDoor.w))
    {
        len=(-3.45-p.z)/d.z;
        return 0;
    }
    Hit h=hits[q.CommittedPrimitiveIndex()];
    float3 n=h.normalAndFixture.xyz;
    if(dot(n,d)>0) n=-n;
    float3 at=p+d*len+n*.004;
    if(!ClearPath(p,at,c.upDoor.w)) return 0;
    float3 sum=0;
    [loop] for(uint j=0;j<uint(c.features.x);j++)
    {
        Emitter e=c.sources[j];
        if(c.upDoor.w<=0 && !ClearPath(p,e.positionRange.xyz,0)) continue;
        float3 v=e.positionRange.xyz-at;
        float z=length(v);
        if(z>=e.positionRange.w || z<=.005 || dot(v,n)<=0) continue;
        v/=z;
        float cone=e.axisOuter.w< -1?1:smoothstep(e.axisOuter.w,e.inner.x,-dot(e.axisOuter.xyz,v));
        if(cone<=0 || Blocked(at,v,z-.002,c.upDoor.w)) continue;
        float f=z/e.positionRange.w;
        float att=1-f*f*f*f;
        sum+=e.powerRadius.rgb*(cone*dot(n,v)*att*att/(z*z+e.powerRadius.w*e.powerRadius.w));
    }
    // The corresponding analytic lights already provide the direct
    // component. Visible filaments belong in the specular capture only.
    float3 source=c.bulb[uint(h.normalAndFixture.w)].rgb*h.albedoAndEmission.w;
    return sum*h.albedoAndEmission.rgb*.31831 + (reflection?source:0);
}

// One group per half-metre sample. No screen history, sample jitter or
// dependence on the camera. Six lobes carry irradiance/pi and distance moments.
groupshared float4 energy[64];
groupshared float2 moments[64];
[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID,uint lane : SV_GroupIndex)
{
    if(group.y>=8)
    {
        if(group.x>=16) return;
        uint tile=(group.y-8)/16;
        uint2 ij=uint2(group.x*8+(lane&7),((group.y-8)%16)*8+lane/8);
        float2 s=(ij+.5)/64-1;
        float3 d=float3(s,1-abs(s.x)-abs(s.y));
        if(d.z<0) d.xy=OctWrap(d.xy);
        float distance;
        float3 color=0;
        distance=0;
        if(view[0].features.w) color=Trace(ProbeCenter(tile),normalize(d),distance,true);
        specular[ij+uint2(0,128*tile)]=float4(color,distance);
        return;
    }
    float3 p=Origin+.5*float3(group.x%18,group.y,group.x/18);
    float4 flux[6];
    float2 dist[6];
    [unroll] for(int k=0;k<6;k++){flux[k]=0;dist[k]=0;}
    uint count=uint(view[0].features.y);
    [loop] for(uint i=lane;i<count;i+=64)
    {
        float z=1-2*(i+.5)/count;
        float a=2.39996323*i;
        float3 dir=float3(float2(cos(a),sin(a))*sqrt(saturate(1-z*z)),z);
        float distance;
        float3 L=Trace(p,dir,distance,false);
        [unroll] for(int j=0;j<6;j++)
        {
            float w=saturate(dir[j/2]*((j&1)?-1:1));
            flux[j]+=float4(min(L,4),1)*w;
            dist[j]+=float2(distance,distance*distance)*w;
        }
    }
    [loop] for(int face=0;face<6;face++)
    {
        energy[lane]=flux[face];
        moments[lane]=dist[face];
        GroupMemoryBarrierWithGroupSync();
        [unroll] for(int stride=32;stride>0;stride>>=1)
        {
            if(lane<stride)
            {
                energy[lane]+=energy[lane+stride];
                moments[lane]+=moments[lane+stride];
            }
            GroupMemoryBarrierWithGroupSync();
        }
        if(lane==0)
        {
            float norm=rcp(max(.0001,energy[0].w));
            uint2 uv=uint2(group.x,group.y*12+face*2);
            cache[uv]=float4(energy[0].rgb,moments[0].x)*norm;
            cache[uv+uint2(0,1)]=float4(moments[0].y*norm,0,0,0);
        }
        GroupMemoryBarrierWithGroupSync();
    }
}
