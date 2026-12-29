#ifndef NGIN_TRACE
#define NGIN_TRACE

// Both tracers return the original triangle index, with a sentinel on
// miss. The caller owns material and instance lookup and transform space.
#ifdef NGIN_INLINE_QUERY
bool NgQuery(RaytracingAccelerationStructure geometry, float3 origin, float3 direction,
             float minimum, bool anyHit, inout float distance, out uint primitive)
{
    RayDesc ray = {origin, minimum, direction, distance};
    RayQuery<RAY_FLAG_NONE> query;
    query.TraceRayInline(geometry, anyHit ? RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH : RAY_FLAG_NONE, 255, ray);
    while (query.Proceed()) {}
    primitive = 0xffffffffu;
    if (query.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
    distance = query.CommittedRayT();
    primitive = query.CommittedPrimitiveIndex();
    return true;
}
#endif

// Two-sided Moller-Trumbore. World scale and mesh precision determine
// the parallelism threshold and tolerance for points on a shared edge.
bool NgHitTriangle(float3 origin, float3 direction, float3 a, float3 e1, float3 e2,
                   float parallel, float tolerance, out float distance)
{
    distance = 0;
    float3 h = cross(direction, e2);
    float det = dot(e1, h);
    if (abs(det) < parallel) return false;
    float3 s = origin - a;
    float3 q = cross(s, e1);
    float3 hit = float3(dot(s, h), dot(direction, q), dot(e2, q)) / det;
    distance = hit.z;
    return min(hit.x, hit.y) >= -tolerance && hit.x + hit.y <= 1 + tolerance;
}

bool NgHitBox(float3 low, float3 high, float3 invDirection, float minimum, float maximum)
{
    float3 a = low * invDirection, b = high * invDirection;
    float3 nearT = min(a, b), farT = max(a, b);
    float enter = max(minimum, max(nearT.x, max(nearT.y, nearT.z)));
    float leave = min(maximum, min(farT.x, min(farT.y, farT.z)));
    return enter <= leave;
}
#endif
