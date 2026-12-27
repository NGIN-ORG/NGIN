RaytracingAccelerationStructure forest : register(t0);
RWStructuredBuffer<uint> shadow : register(u1);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    const float2 ground = (pixel + 0.5) * 0.25;
    RayDesc ray;
    ray.Origin = float3(ground.x, 0, ground.y);
    ray.Direction = float3(0.375, 1, 0.25);
    ray.TMin = 0.001;
    ray.TMax = 32;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> query;
    query.TraceRayInline(forest, RAY_FLAG_NONE, 0xff, ray);
    while (query.Proceed()) {}
    shadow[pixel.y * 512 + pixel.x] = query.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 1 : 0;
}
