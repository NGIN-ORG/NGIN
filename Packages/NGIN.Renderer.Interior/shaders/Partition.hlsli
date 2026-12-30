// The separating wall is a zero-thickness mesh. Test its aperture
// analytically as well, including for lights without a shadow-map slot.
static float4 partitionPlane;
bool ClearPath(float3 p,float3 q,float lift)
{
    if(partitionPlane.z<=0) return true;
    // Assign points on the dividing plane to a single room. A product
    // test with >= 0 connects both rooms through a coplanar second hit.
    if((p.z>=partitionPlane.x)==(q.z>=partitionPlane.x)) return true;
    if(lift<=0) return false;
    float2 at=lerp(p.xy,q.xy,(partitionPlane.x-p.z)/(q.z-p.z));
    return abs(at.x-partitionPlane.y)<partitionPlane.z && at.y>=0 && at.y<min(lift,partitionPlane.w);
}
#ifndef PROBE_PASS
static float opening;
#define NGIN_LIGHT_PATH(receiver,source) ClearPath(receiver,source,opening)
#endif
