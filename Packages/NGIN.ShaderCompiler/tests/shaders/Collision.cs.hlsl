#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
StructuredBuffer<int> src : register(t0);

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
RWStructuredBuffer<int> dst : register(u0);

[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    dst[id.x] = src[id.x];
}
