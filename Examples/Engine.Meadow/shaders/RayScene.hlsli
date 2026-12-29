// A surface-offset ray may legitimately hit adjacent trim before
// travelling a millimetre. Keep the existing cutoff for other callers.
#ifndef NGIN_TRACE_MIN
#define NGIN_TRACE_MIN .001
#endif

#ifdef HARDWARE_TRACE
#define NGIN_INLINE_QUERY
#endif
#include "../../../Packages/NGIN.Renderer.Lighting/shaders/Trace.hlsli"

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
    uint primitive;
    NgQuery(scene,from,dir,NGIN_TRACE_MIN,false,distance,primitive);
    return primitive;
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
        bool inside=NgHitBox(node.lo-from,node.hi-from,inv,NGIN_TRACE_MIN,distance);
        uint count=node.next&7u;
        index=(!inside || count) ? node.next>>3 : index+1;
        if(!inside) continue;
        [loop] for(uint j=0;j<count;++j)
        {
            uint id=node.first+j;
            Triangle t=triangles[id];
            float d;
            if(NgHitTriangle(from,dir,t.a,t.edge1,t.edge2,1e-9,0,d) && d>NGIN_TRACE_MIN && d<distance)
            {
                hit=id;
                distance=d;
            }
        }
    }
    return hit;
}
#endif
