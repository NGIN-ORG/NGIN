#include "Grove.hlsli"
#include "GroveBatch.hlsli"
#ifndef AMPLIFIED
StructuredBuffer<uint> visible : register(t1);
#endif
StructuredBuffer<uint> triangles : register(t3);

[outputtopology("triangle")]
[numthreads(LANES, 1, 1)]
void main(uint group : SV_GroupID, uint lane : SV_GroupIndex,
#ifdef AMPLIFIED
          in payload ClusterBatch batch,
#endif
          out vertices Surface points[28], out indices uint3 faces[24])
{
#ifdef AMPLIFIED
    const uint tree = batch.ids[group];
#else
    if (group >= visible[0]) return;
    const uint tree = visible[group + 1];
#endif
    SetMeshOutputCounts(28, 24);
    if (lane < 28) points[lane] = Project(tree, lane);
    if (lane < 24)
        faces[lane] = uint3(triangles[3 * lane], triangles[3 * lane + 1], triangles[3 * lane + 2]);
}
