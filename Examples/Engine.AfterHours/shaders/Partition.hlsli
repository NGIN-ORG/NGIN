// The separating wall is a zero-thickness mesh. Test its aperture
// analytically as well, including for lights without a shadow-map slot.
bool ClearPath(float3 p,float3 q,float lift)
{
    // Assign points on the dividing plane to a single room. A product
    // test with >= 0 connects both rooms through a coplanar second hit.
    if((p.z>=-3.45)==(q.z>=-3.45)) return true;
    if(lift<=0) return false;
    float2 at=lerp(p.xy,q.xy,(-3.45-p.z)/(q.z-p.z));
    return abs(at.x-2.4)<1 && at.y>=0 && at.y<min(lift,2.38);
}
#ifndef PROBE_PASS
static float opening;
#define NGIN_LIGHT_PATH(receiver,source) ClearPath(receiver,source,opening)
#endif
