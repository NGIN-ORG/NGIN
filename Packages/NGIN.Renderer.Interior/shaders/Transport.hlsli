#define PROBE_PASS
#include "Partition.hlsli"
#include "Frame.hlsli"
#ifndef COMPUTE_TRAVERSAL
RaytracingAccelerationStructure room : register(t0);
#define SOFTWARE_SLOT t6
#define NGIN_INLINE_QUERY
#endif
#include "../../NGIN.Renderer.Lighting/shaders/Trace.hlsli"
#include "../../NGIN.Renderer.Lighting/shaders/Reflection.hlsli"
#include "Software.hlsli"
struct Hit { float4 normalAndFixture, albedoAndEmission; };
StructuredBuffer<Hit> hits : register(t1);
StructuredBuffer<Camera> view : register(t2);
RWTexture2D<float4> cache : register(u3);
RWTexture2D<float4> specular : register(u4);
#ifdef REBOUND
Texture2D<float4> field : register(t5);
#ifndef SURFACE_GI
#include "Bounce.hlsli"
#endif
#endif
#ifdef SURFACE_GI
#define NGIN_PATCH_SLOT t8
#define NGIN_PATCH_VISIBLE(a,b,d) ClearPath(a,b,d)
#include "../../NGIN.Renderer.Lighting/shaders/SurfaceAtlas.hlsli"
#endif
StructuredBuffer<float4> grid : register(t7);

bool Intersect(float3 p,float3 d,bool anyHit,inout float len,out uint primitive)
{
    Camera c=view[0];
#ifdef COMPUTE_TRAVERSAL
    return SoftwareTrace(p,d,c.options.xyz,anyHit,len,primitive);
#else
    bool hit=NgQuery(room,p,d,.002,anyHit,len,primitive);
    if(hit && anyHit) return true;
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
        len=(partitionPlane.x-p.z)/d.z;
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
    if(partitionPlane.z>0 && abs(at.z-partitionPlane.x)<.0002) at.z=partitionPlane.x+sign(p.z-partitionPlane.x)*.001;
    if(!ClearPath(p,at,c.upDoor.w)) return 0;
    float3 sum=0;
#ifdef SURFACE_GI
    // Draw one candidate from all contributing lights in the hit cell.
    // The full sum is the control. This only saves visibility rays.
    bool sampled=c.scene.y!=0 && !reflection;
    uint rng=asuint(d.x)^(asuint(d.y)*747796405u)^(asuint(at.z)*2891336453u);
    float total=0;
    float3 chosen=0, direction=0;
    float distanceToLight=0;
#endif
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
            if(cone<=0) continue;
            float f=z/positionRange.w;
            float att=1-f*f*f*f;
            float3 flux=powerRadius.rgb*(cone*dot(n,v)*att*att/(z*z+powerRadius.w*powerRadius.w));
#ifdef SURFACE_GI
            if(sampled)
            {
                float weight=dot(flux,float3(.2126,.7152,.0722));
                if(weight<=0) continue;
                total+=weight;
                rng=rng*747796405u+2891336453u;
                uint bitsOut=((rng>>((rng>>28u)+4u))^rng)*277803737u;
                float u=(((bitsOut>>22u)^bitsOut)>>8u)*(1.0/16777216.0);
                if(u*total<weight)
                {
                    chosen=flux/weight;
                    direction=v;
                    distanceToLight=z;
                }
                continue;
            }
#endif
            if(!Blocked(at,v,z-.002,c.upDoor.w)) sum+=flux;
        }
    }
#ifdef SURFACE_GI
    if(sampled && total>0 && !Blocked(at,direction,distanceToLight-.002,c.upDoor.w))
        sum=chosen*total;
#endif
    // The corresponding analytic lights already provide the direct
    // component. Visible filaments belong in the specular capture only.
    float3 source=c.bulb[uint(h.normalAndFixture.w)].rgb*h.albedoAndEmission.w;
    float3 irradiance=sum*.31831;
#ifdef REBOUND
    // One additional diffuse reflection from the first, immutable solve.
    // Rebuild on every change instead of feeding the previous frame back.
#ifdef SURFACE_GI
    float moving=primitive>=uint(c.options.w)?1:0;
    irradiance+=LookupSurface(at,n,c.upDoor.w,float4(c.options.xyz*moving,moving));
#else
    irradiance+=Bounce(at,n,c.upDoor.w,c.quality.y!=0,c.quality.w!=0);
#endif
#endif
    return irradiance*h.albedoAndEmission.rgb+(reflection?source:0);
}

#ifdef SURFACE_GI
Texture2D<float4> previousSurface : register(t9);
#include "../../NGIN.Renderer.Lighting/shaders/SurfaceSolve.hlsli"
#else
float3 TraceProbe(float3 p,float3 d,uint sampleIndex,out float distance,out float inside)
{
    return Trace(p,d,distance,false,inside);
}
#include "../../NGIN.Renderer.Lighting/shaders/ProbeIntegrate.hlsli"
#endif

[numthreads(64,1,1)]
void main(uint3 group : SV_GroupID,uint lane : SV_GroupIndex)
{
    partitionPlane=view[0].partition;
#ifdef SURFACE_GI
    uint width,rows;
    cache.GetDimensions(width,rows);
#else
    uint rows=8;
#endif
    if(group.y>=rows)
    {
        uint size,height;
        specular.GetDimensions(size,height);
        if(group.x>=size/8) return;
        uint tile=(group.y-rows)/(size/8);
        uint2 ij=uint2(group.x*8+(lane&7),((group.y-rows)%(size/8))*8+lane/8);
        float2 s=(ij+.5)*(2./size)-1;
        float3 d=float3(s,1-abs(s.x)-abs(s.y));
        if(d.z<0) d.xy=NgOctWrap(d.xy);
        float distance,inside;
        float3 color=0;
        distance=0;
        if(view[0].features.w) color=Trace(ProbeCenter(tile,view[0].quality.y!=0),normalize(d),distance,true,inside);
        specular[ij+uint2(0,size*tile)]=float4(color,distance);
        return;
    }
    if(view[0].features.y==0) return;
#ifdef SURFACE_GI
    IntegrateSurface(group.xy,lane,uint(view[0].features.y),view[0].options.xyz);
#else
    bool lab=view[0].quality.y!=0;
    float3 p=FieldOrigin(lab)+FieldStep(lab)*float3(group.x%18,group.y,group.x/18);
    IntegrateProbe(group.xy,lane,p,uint(view[0].features.y));
#endif
}
