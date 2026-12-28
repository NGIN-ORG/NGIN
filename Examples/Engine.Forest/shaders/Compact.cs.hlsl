#include "Camera.hlsli"

struct Group
{
    float3 center;
    uint first;
    float3 halfExtent;
    uint count;
};
StructuredBuffer<Camera> view : register(t0);
StructuredBuffer<Group> groups : register(t1);
StructuredBuffer<uint> visible : register(t2);
RWStructuredBuffer<uint> arguments : register(u3);

// Keep the order of the input clusters for equal-depth fragments. One
// workgroup scans contiguous ranges, independent of wave size and dispatch
// order. The CPU has already checked the maximum total command count.
groupshared uint prefix[256];
[numthreads(256, 1, 1)]
void main(uint lane : SV_GroupIndex)
{
    uint capacity = (uint)view[0].upGroups.w;
    uint length = (capacity + 255) / 256;
    uint first = length * lane;
    uint end = min(first + length, capacity);
    uint count = 0;
    for (uint id = first; id < end; ++id) count += visible[id];
    prefix[lane] = count;
    GroupMemoryBarrierWithGroupSync();
    [unroll]
    for (uint stride = 1; stride < 256; stride *= 2)
    {
        uint left = lane >= stride ? prefix[lane - stride] : 0;
        GroupMemoryBarrierWithGroupSync();
        prefix[lane] += left;
        GroupMemoryBarrierWithGroupSync();
    }

    uint slot = prefix[lane] - count;
    for (uint id = first; id < end; ++id)
    {
        if (!visible[id]) continue;
        Group box = groups[id];
#ifdef MESH_OUTPUT
        for (uint i = 0; i < visible[id]; ++i)
        {
            arguments[slot * 2] = box.first + i * 384;
            arguments[slot * 2 + 1] = min(box.count - i * 384, 384u);
            ++slot;
        }
#else
        uint base = slot++ * 5;
        arguments[base] = box.count;
        arguments[base + 1] = 1;
        arguments[base + 2] = box.first;
        arguments[base + 3] = 0;
        arguments[base + 4] = 0;
#endif
    }
}
