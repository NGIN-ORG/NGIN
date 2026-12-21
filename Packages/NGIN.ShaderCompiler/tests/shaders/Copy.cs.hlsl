#include "Common.hlsli"

#ifdef __spirv__
[[vk::binding(1, 0)]]
#endif
StructuredBuffer<float4> sourceValues : register(t0);

#ifdef __spirv__
[[vk::binding(2, 0)]]
#endif
RWStructuredBuffer<float4> resultValues : register(u0);

[numthreads(32, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x < count)
        resultValues[id.x] = sourceValues[id.x];
}
