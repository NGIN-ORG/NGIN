// Trace both sides of each anchor. An open partition can face different
// rooms and a one-sided material normal need not point at the camera.
groupshared float4 sums[64];
void IntegrateSurface(uint2 group,uint lane,uint count,float3 translation)
{
    uint id=group.y*512+group.x;
    float4 layout=SurfaceRow(0);
    if(id>=uint(layout.w)) return;
    uint start=uint(layout.z)+id*2;
    float4 a=SurfaceRow(start);
    float3 n=SurfaceRow(start+1).xyz;
    float3 origin=a.xyz+translation*a.w;
    // Each hemisphere gets half the requested directions. Cosine weighting
    // is in the sampling density so the mean estimates irradiance / pi.
    float3 tangent=normalize(cross(n,abs(n.y)<.9?float3(0,1,0):float3(0,0,1)));
    float3 bitangent=cross(n,tangent);
    float signZ=lane<32?1:-1;
    float3 startPoint=origin+n*(signZ*.004);
    float4 accum=0;
    [loop] for(uint i=lane;i<count;i+=64)
    {
        uint j=(i>>6)*32+(i&31);
        float r2=(j+.5)*2/count;
        float angle=2.39996323*j;
        float3 d=n*(signZ*sqrt(saturate(1-r2)))+sqrt(r2)*(cos(angle)*tangent+sin(angle)*bitangent);
        float distance,inside;
        accum+=float4(min(Trace(startPoint,d,distance,false,inside),4),1);
    }
    sums[lane]=accum;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint stride=16;stride>0;stride>>=1)
    {
        if((lane&31)<stride) sums[lane]+=sums[lane+stride];
        GroupMemoryBarrierWithGroupSync();
    }
    if((lane&31)==0)
        cache[uint2(group.x*2+(lane>>5),group.y)]=float4(sums[lane].rgb/max(1,sums[lane].w),1);
}
