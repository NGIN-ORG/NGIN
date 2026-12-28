struct Triangle
{
    float3 a; float emissive;
    float3 edge1; float red;
    float3 edge2; float green;
    float3 n; float blue;
};
StructuredBuffer<Triangle> triangles : register(t6);
static const uint Miss=0xffffffffu;

#ifdef HARDWARE_TRACE
RaytracingAccelerationStructure scene : register(t7);

uint TraceScene(float3 from,float3 dir,inout float distance)
{
    RayDesc r={from,.001,dir,distance};
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(scene,RAY_FLAG_NONE,0xff,r);
    while(q.Proceed()) {}
    if(q.CommittedStatus()!=COMMITTED_TRIANGLE_HIT) return Miss;
    distance=q.CommittedRayT();
    return q.CommittedPrimitiveIndex();
}
#else
struct Node { float3 lo; uint next; float3 hi; uint first; };
StructuredBuffer<Node> tree : register(t7);

uint TraceScene(float3 from,float3 dir,inout float distance)
{
    float3 inv=rcp(float3(abs(dir.x)<1e-9?1e-9:dir.x,abs(dir.y)<1e-9?1e-9:dir.y,abs(dir.z)<1e-9?1e-9:dir.z));
    uint index=0, hit=Miss;
    [loop] while(index<(uint)settings[0].strengths.w)
    {
        Node node=tree[index];
        float3 a=(node.lo-from)*inv,b=(node.hi-from)*inv;
        float3 nearT=min(a,b),farT=max(a,b);
        float lo=max(.001,max(nearT.x,max(nearT.y,nearT.z)));
        float hi=min(distance,min(farT.x,min(farT.y,farT.z)));
        uint count=node.next&7u;
        index=(lo>hi || count) ? node.next>>3 : index+1;
        if(lo>hi) continue;
        [loop] for(uint j=0;j<count;++j)
        {
            uint id=node.first+j;
            Triangle t=triangles[id];
            float3 h=cross(dir,t.edge2);
            float det=dot(h,t.edge1);
            if(abs(det)<1e-9) continue;
            float3 s=from-t.a;
            float u=dot(s,h)/det;
            float3 p=cross(s,t.edge1);
            float v=dot(dir,p)/det;
            float d=dot(t.edge2,p)/det;
            if(u>=0 && v>=0 && u+v<=1 && d>.001 && d<distance)
            {
                hit=id;
                distance=d;
            }
        }
    }
    return hit;
}
#endif
