RaytracingAccelerationStructure scene : register(t0);
RWStructuredBuffer<uint2> hits : register(u1);

[numthreads(3, 1, 1)]
void main(uint i : SV_DispatchThreadID)
{
    RayDesc ray;
    ray.Origin = float3(i, 0, 0);
    ray.Direction = float3(0, 0, 1);
    ray.TMin = 0.001;
    ray.TMax = 4;
    RayQuery<RAY_FLAG_NONE> query;
    query.TraceRayInline(scene, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed()) {}
    uint2 hit = 0;
    if (query.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
        hit = uint2(query.CommittedPrimitiveIndex() + 1, round(100 * query.CommittedRayT()));
    hits[i] = hit;
}
