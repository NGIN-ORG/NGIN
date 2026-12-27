#include "Meshlet.hlsli"

StructuredBuffer<View> views : register(t0);
StructuredBuffer<Level> levels : register(t1);
StructuredBuffer<uint> counts : register(t2);
RWStructuredBuffer<uint> args : register(u3);
RWStructuredBuffer<uint> drawCount : register(u4);

[numthreads(64,1,1)]
void main(uint id : SV_DispatchThreadID)
{
    if (id >= views[0].levels) return;
    uint count = counts[id];
    if (!count) return;
    uint draw;
    InterlockedAdd(drawCount[0], 1, draw);
    // Capacity equals the number of bins. SV_InstanceID starts at zero
    // on both APIs and the vertex remap identifies its own bin.
    args[5 * draw] = levels[id].indexCount;
    args[5 * draw + 1] = count;
    args[5 * draw + 2] = levels[id].firstIndex;
    args[5 * draw + 3] = 0;
    args[5 * draw + 4] = 0;
}
