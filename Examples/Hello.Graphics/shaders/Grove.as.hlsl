#include "GroveBatch.hlsli"
StructuredBuffer<uint> visible : register(t1);
groupshared ClusterBatch batch;

[numthreads(32, 1, 1)]
void main(uint group : SV_GroupID, uint lane : SV_GroupIndex)
{
    const uint first = group * 32;
    const uint size = min(32u, visible[0] - first);
    if (lane < size)
        batch.ids[lane] = visible[first + lane + 1];
    DispatchMesh(size, 1, 1, batch);
}
