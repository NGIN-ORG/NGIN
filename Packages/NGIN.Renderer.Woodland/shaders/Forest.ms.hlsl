#include "Canopy.hlsli"

// Each record covers at most 32 hard-edged triangles. The indexed path
// uses the very same corner stream, including per-corner bending weights.
StructuredBuffer<uint> visible : register(t4);

[outputtopology("triangle")]
[numthreads(32, 1, 1)]
void main(uint3 group : SV_GroupID, uint thread : SV_GroupIndex,
          out vertices Surface verticesOut[96], out indices uint3 indicesOut[32])
{
    uint skip = group.y * 96;
    uint first = visible[group.x * 2] + skip;
    uint total = visible[group.x * 2 + 1];
    uint count = total > skip ? min(96u,total - skip) : 0;
    SetMeshOutputCounts(count, count / 3);
    if (thread * 3 < count) indicesOut[thread] = thread * 3 + uint3(0,1,2);
    [unroll] for (uint i = 0; i < 3; ++i)
    {
        uint at = thread + i * 32;
        if (at < count) verticesOut[at] = ShadeVertex(first + at);
    }
}
