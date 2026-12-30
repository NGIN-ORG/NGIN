#define PIXEL_REFERENCE
#include "Bounce.hlsli"
#include "DDGI.hlsli"

StructuredBuffer<uint> work : register(t3);
RWStructuredBuffer<float4> atlas : register(u4);

// Up to 512 paths. Cache current ray records for both projections. Distance
// needs much finer angular resolution than the cosine-filtered irradiance.
groupshared float4 incidentLight[512];
groupshared float3 directions[512];
groupshared float4 geometry[14];
groupshared float4 placement;
groupshared uint noisy;
groupshared float packedMoments[64];

float3 GeometryDirection(uint lane)
{
    if(lane<6)
    {
        float3 v=0;
        v[lane/2]=(lane&1)?-1:1;
        return v;
    }
    return normalize(float3((lane&1)?-1:1,(lane&2)?-1:1,(lane&4)?-1:1));
}

// The fourteen short rays never rotate. Geometry classification must not
// fluctuate with the progressive path sequence or the current lighting.
float4 Place(float3 spacing,uint flags)
{
    float unit=min(spacing.x,min(spacing.y,spacing.z));
    float front=1e6,back=1e6;
    float3 frontNormal=0,escape=0;
    uint backfaces=0;
    [unroll] for(uint j=0;j<14;j++)
    {
        float4 hit=geometry[j];
        if(hit.w<0)
        {
            if(-hit.w<unit) backfaces++;
            if(-hit.w<back)
            {
                back=-hit.w;
                escape=GeometryDirection(j);
            }
        }
        else if(hit.w<front)
        {
            front=hit.w;
            frontNormal=hit.xyz;
        }
    }
    float clearance=.15*unit;
    float3 move=0;
    bool inside=backfaces>=9;
    if(flags&1u)
    {
        if(inside && back+clearance<.44*unit)
        {
            move=escape*(back+clearance);
            inside=false;
        }
        else if(!inside && front<clearance)
            move=frontNormal*(clearance-front);
    }
    // Cells deep inside solids or far from all potential receivers remain
    // dormant until their address is recycled or geometry changes.
    bool dormant=(flags&2u) && (inside || min(front,back)>1.65*length(spacing));
    return float4(move,dormant?0:1);
}

float2 BlendDistance(float2 current,uint row,uint channel,float blend)
{
    if(blend>=1) return current;
    return lerp(UnpackDistance(atlas[row][channel]),current,blend);
}

[numthreads(64,1,1)]
void main(uint group : SV_GroupID,uint lane : SV_GroupIndex)
{
    skyView=settings[0].camera;
    uint item=work[group], logical=item&65535u, sequence=item>>16;
    uint flags=uint(settings[0].cascade[0].z);
    Grid g=ProbeGrid(GridLevel(logical));
    int3 k=LogicalCell(g,logical);
    uint base=CellAddress(g,k);
    float3 home=g.origin+k*g.spacing;
    if(lane==0)
    {
        placement=atlas[base];
        noisy=0;
    }
    GroupMemoryBarrierWithGroupSync();
    if(placement.w<0)
    {
        if(lane<6 || (lane<14 && (flags&3u)))
        {
            float3 d=GeometryDirection(lane);
            float len=1.7*length(g.spacing);
            // Straddle the nominal position so the scene's near-ray cutoff
            // cannot hide a face coincident with a lattice centre.
            uint hit=TraceScene(home-d*.002,d,len);
            len=max(.00001,len-.002);
            float3 n=0;
            if(hit!=Miss) n=triangles[hit].n;
            geometry[lane]=float4(n,dot(n,d)>0?-len:len);
        }
        GroupMemoryBarrierWithGroupSync();
        if(lane==0)
            placement=(flags&3u)?Place(g.spacing,flags):float4(0,0,0,1);
        GroupMemoryBarrierWithGroupSync();

        // Distance moments smear narrow walls at grazing angles. Preserve the
        // six axial measurements separately and bound interpolation at planar
        // faces. Only a relocated probe needs to recast these from its new home.
        if(lane<6)
        {
            float3 d=GeometryDirection(lane);
            float4 wall=geometry[lane];
            if(any(placement.xyz!=0))
            {
                float distance=1.7*length(g.spacing);
                uint hit=TraceScene(home+placement.xyz-d*.002,d,distance);
                distance=max(.00001,distance-.002);
                float3 n=0;
                if(hit!=Miss) n=triangles[hit].n;
                wall=float4(n,distance);
            }
            geometry[lane]=float4(wall.xyz,abs(dot(wall.xyz,d))>.9999?abs(wall.w):64);
        }
        GroupMemoryBarrierWithGroupSync();
        if(lane==0)
        {
            // Moving away from the closest face can leave a probe embedded
            // in a second face at a corner. Reject unresolved intersections.
            if(flags&2u)
            {
                [unroll] for(uint j=0;j<6;j++)
                    if(geometry[j].w<.002) placement.w=0;
            }
            atlas[base]=placement;
            atlas[base+24]=float4(PackDistance(float2(geometry[0].w,geometry[1].w)),
                                  PackDistance(float2(geometry[2].w,geometry[3].w)),
                                  PackDistance(float2(geometry[4].w,geometry[5].w)),0);
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane==0) atlas[base+1]=float4(home,settings[0].cascade[0].x);
    if(placement.w==0) return;

    // Four pilot sweeps decide whether a dim lobe is carried by very few
    // paths. Only subsequent sweeps may use the higher count. Keep equal
    // weight per sweep so the pilot cannot bias its own contribution.
    bool pilot=(flags&16u) && sequence<4;
    uint count=uint(sequence>=4 && placement.w==2 ? settings[0].cascade[3].w : settings[0].cascade[3].x);
    float3 p=home+placement.xyz;
    uint seed=MixBits(asuint(home.x)^MixBits(asuint(home.y))^MixBits(asuint(home.z)));
    float phase=frac(Random01(seed)+sequence*.75487766)*6.283185;
    float offset=frac(Random01(seed)+sequence*.56984029);
    float blend=rcp(1.0+sequence);
    [loop] for(uint i=lane;i<count;i+=64)
    {
        float z=1-2*(i+offset)/count;
        float a=2.39996323*i+phase;
        float3 dir=float3(float2(cos(a),sin(a))*sqrt(saturate(1-z*z)),z);
        float distance,inside;
        uint rng=MixBits(seed+i+sequence*1024u);
        float3 L=Incident(p,dir,rng,distance,inside);
        // Clip the influence of a miss on distance statistics only. Probe
        // energy comes from the same full-length path as the surface cache.
        directions[i]=dir;
        incidentLight[i]=float4(min(L,4),min(distance,2.5*length(g.spacing)));
    }
    GroupMemoryBarrierWithGroupSync();

    if(lane<6)
    {
        float4 flux=0;
        float2 dist=0;
        float squares=0;
        [loop] for(uint j=0;j<count;j++)
        {
            float w=saturate(directions[j][lane/2]*((lane&1)?-1:1));
            float4 rayHit=incidentLight[j];
            flux+=float4(rayHit.xyz,1)*w;
            if(pilot)
            {
                float energy=dot(rayHit.xyz,float3(.2126,.7152,.0722))*w;
                squares+=energy*energy;
            }
            dist+=float2(1,rayHit.w)*rayHit.w*w;
        }
        float norm=rcp(max(flux.w,.00001));
        float3 value=flux.xyz*norm;
        if(pilot)
        {
            float sum=dot(flux.xyz,float3(.2126,.7152,.0722));
            // Effective contributing paths = sum(E)^2 / sum(E^2).
            if(sum*norm>.0001 && sum*norm<.06 && sum*sum<max(2,.06*count)*squares)
                InterlockedOr(noisy,1u);
        }
        uint row=base+2+lane;
        if(sequence) value=lerp(atlas[row].rgb,value,blend);
        atlas[row]=float4(value,PackDistance(BlendDistance(dist*norm,row,3,blend)));
    }

    if(pilot)
    {
        GroupMemoryBarrierWithGroupSync();
        // A relight restarts at sequence zero in the same physical cell.
        if(lane==0)
            atlas[base]=float4(placement.xyz,(noisy || (sequence && placement.w==2)) ? 2 : 1);
    }

    if(flags&4u)
    {
        float2 uv=(uint2(lane%8,lane/8)+.5)/8;
        float3 dir=DecodeOct(uv);
        float3 moments=0;
        [loop] for(uint j=0;j<count;j++)
        {
            float w=saturate(dot(directions[j],dir));
            w*=w; w*=w; w*=w; w*=w;
            if(count>=64) w*=w;
            float d=incidentLight[j].w;
            moments+=float3(d,d*d,1)*w;
        }
        uint row=base+8+lane/4;
        float2 current=moments.xy/max(1e-8,moments.z);
        // One owner per float4. A component UAV store can otherwise become
        // a read-modify-write on some backends.
        packedMoments[lane]=PackDistance(BlendDistance(current,row,lane%4,blend));
        GroupMemoryBarrierWithGroupSync();
        if(lane<16)
        {
            uint first=lane*4;
            atlas[base+8+lane]=float4(packedMoments[first],packedMoments[first+1],
                                       packedMoments[first+2],packedMoments[first+3]);
        }
    }
}
