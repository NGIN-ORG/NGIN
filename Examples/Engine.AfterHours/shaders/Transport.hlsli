#define PROBE_PASS
#include "Partition.hlsli"
#include "Frame.hlsli"
#ifndef COMPUTE_TRAVERSAL
RaytracingAccelerationStructure room : register(t0);
#define SOFTWARE_SLOT t6
#endif
#include "Software.hlsli"
struct Hit { float4 normalAndFixture, albedoAndEmission; };
StructuredBuffer<Hit> hits : register(t1);
StructuredBuffer<Camera> view : register(t2);
RWTexture2D<float4> cache : register(u3);
RWTexture2D<float4> specular : register(u4);
#ifdef REBOUND
Texture2D<float4> field : register(t5);
#include "Bounce.hlsli"
#endif
StructuredBuffer<float4> grid : register(t7);

bool Intersect(float3 p,float3 d,bool anyHit,inout float len,out uint primitive)
{
    Camera c=view[0];
#ifdef COMPUTE_TRAVERSAL
    return SoftwareTrace(p,d,c.options.xyz,anyHit,len,primitive);
#else
    RayDesc r={p,.002,d,len};
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(room,anyHit?RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH:RAY_FLAG_NONE,255,r);
    while(q.Proceed()) {}
    bool hit=q.CommittedStatus()==COMMITTED_TRIANGLE_HIT;
    primitive=0;
    if(hit)
    {
        if(anyHit) return true;
        len=q.CommittedRayT();
        primitive=q.CommittedPrimitiveIndex();
    }
    // Keep the cart in its local frame. Both paths translate the ray,
    // leaving the 1.5M-triangle shop untouched during motion.
    uint moving;
    if(SoftwareTrace(p,d,c.options.xyz,anyHit,len,moving))
    {
        primitive=moving+uint(c.options.w);
        return true;
    }
    return hit;
#endif
}
bool Blocked(float3 p,float3 d,float len,float lift)
{
    if(!ClearPath(p,p+len*d,lift)) return true;
    uint primitive;
    return Intersect(p,d,true,len,primitive);
}
float3 Trace(float3 p,float3 d,out float len,bool reflection,out float inside)
{
    inside=0;
    Camera c=view[0];
    len=12;
    uint primitive;
    if(!Intersect(p,d,false,len,primitive)) return 0;
    if(!ClearPath(p,p+d*max(0,len-.001),c.upDoor.w))
    {
        len=(-3.45-p.z)/d.z;
        return 0;
    }
    Hit h=hits[primitive];
    float3 n=h.normalAndFixture.xyz;
    if(dot(n,d)>0)
    {
        // A probe enclosed by geometry sees nearby back faces in most
        // directions. One two-sided partition alone should never reject it.
        inside=len<1.5 ? 1 : 0;
        n=-n;
    }
    float3 at=p+d*len+n*.004;
    // Classify near-coplanar hits on the probe side, as in the raster pass.
    if(abs(at.z+3.45)<.0002) at.z=p.z>-3.45?-3.449:-3.451;
    if(!ClearPath(p,at,c.upDoor.w)) return 0;
    float3 sum=0;
    int3 coord=clamp(int3(floor((at-float3(-4.5,0,-7))/1.5)),0,int3(8,2,7));
    uint cell=coord.x+9*(coord.y+3*coord.z);
    [loop] for(uint group=0;group*32<uint(c.features.x);++group)
    {
        uint bits=asuint(grid[2048+cell*4+group/4])[group%4];
        [loop] while(bits)
        {
            uint j=4*(group*32+firstbitlow(bits));
            bits &= bits-1;
            float4 positionRange=grid[j];
            float4 axisOuter=grid[j+2];
            float4 powerRadius=grid[j+1];
            if(c.upDoor.w<=0 && !ClearPath(p,positionRange.xyz,0)) continue;
            float3 v=positionRange.xyz-at;
            float z=length(v);
            if(z>=positionRange.w || z<=.005 || dot(v,n)<=0) continue;
            v/=z;
            float cone=axisOuter.w< -.5?1:smoothstep(axisOuter.w,grid[j+3].x,-dot(axisOuter.xyz,v));
            if(cone<=0 || Blocked(at,v,z-.002,c.upDoor.w)) continue;
            float f=z/positionRange.w;
            float att=1-f*f*f*f;
            sum+=powerRadius.rgb*(cone*dot(n,v)*att*att/(z*z+powerRadius.w*powerRadius.w));
        }
    }
    // The corresponding analytic lights already provide the direct
    // component. Visible filaments belong in the specular capture only.
    float3 source=c.bulb[uint(h.normalAndFixture.w)].rgb*h.albedoAndEmission.w;
    float3 irradiance=sum*.31831;
#ifdef REBOUND
    // One additional diffuse reflection from the first, immutable solve.
    // Rebuild on every change instead of feeding the previous frame back.
    irradiance+=Bounce(at,n,c.upDoor.w,c.quality.y!=0,c.quality.w!=0);
#endif
    return irradiance*h.albedoAndEmission.rgb+(reflection?source:0);
}

// One group per diffuse probe. No screen history, sample jitter or
// dependence on the camera. Six lobes carry irradiance/pi and distance moments.
groupshared float4 energy[64];
groupshared float3 moments[64];
[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID,uint lane : SV_GroupIndex)
{
    if(group.y>=8)
    {
        uint size,height;
        specular.GetDimensions(size,height);
        if(group.x>=size/8) return;
        uint tile=(group.y-8)/(size/8);
        uint2 ij=uint2(group.x*8+(lane&7),((group.y-8)%(size/8))*8+lane/8);
        float2 s=(ij+.5)*(2./size)-1;
        float3 d=float3(s,1-abs(s.x)-abs(s.y));
        if(d.z<0) d.xy=OctWrap(d.xy);
        float distance,inside;
        float3 color=0;
        distance=0;
        if(view[0].features.w) color=Trace(ProbeCenter(tile,view[0].quality.y!=0),normalize(d),distance,true,inside);
        specular[ij+uint2(0,size*tile)]=float4(color,distance);
        return;
    }
    bool lab=view[0].quality.y!=0;
    float3 p=FieldOrigin(lab)+FieldStep(lab)*float3(group.x%18,group.y,group.x/18);
    float4 flux[6];
    float2 dist[6];
    float backfaces=0;
    [unroll] for(int k=0;k<6;k++){flux[k]=0;dist[k]=0;}
    uint count=uint(view[0].features.y);
    [loop] for(uint i=lane;i<count;i+=64)
    {
        float z=1-2*(i+.5)/count;
        float a=2.39996323*i;
        float3 dir=float3(float2(cos(a),sin(a))*sqrt(saturate(1-z*z)),z);
        float distance,inside;
        float3 L=Trace(p,dir,distance,false,inside);
        backfaces+=inside;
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
        moments[lane]=float3(dist[face],backfaces);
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
            cache[uv]=float4(energy[0].rgb*norm,1);
            float confidence=1-smoothstep(.57,.84,moments[0].z/max(1,count));
            float mean=moments[0].x*norm;
            // Compute variance once per refresh, shared by every receiver.
            float variance=max(.001,moments[0].y*norm-mean*mean);
            cache[uv+uint2(0,1)]=float4(variance,confidence,mean,0);
        }
        GroupMemoryBarrierWithGroupSync();
    }
}
