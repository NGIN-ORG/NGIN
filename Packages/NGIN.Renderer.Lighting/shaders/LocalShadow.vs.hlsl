struct Translation
{
    float3 offset;
    uint first;
};
struct LocalFace
{
    float4 origin, right, up, forward, projection;
    Translation shutter, translated;
    uint firstBatch, instancesPerBatch, padding0, padding1;
};
StructuredBuffer<float> localPositions : register(t0);
StructuredBuffer<LocalFace> localFace : register(t1);
StructuredBuffer<uint2> localBatches : register(t2);

float4 main(uint vertex : SV_VertexID, uint instance : SV_InstanceID) : SV_Position
{
    // The immutable sequential index buffer has 32 triangles per face.
    // Each draw starts at instance zero on every backend. An instance
    // covers the next 32 triangles in its visible caster batch.
    LocalFace face = localFace[vertex / 96];
    uint2 batch = localBatches[face.firstBatch + instance / face.instancesPerBatch];
    uint offset = (instance % face.instancesPerBatch) * 96 + vertex % 96;
    if (offset >= batch.y) return float4(0, 0, 0, 1);
    uint id = batch.x + offset;
    float3 pos = float3(localPositions[id * 3], localPositions[id * 3 + 1], localPositions[id * 3 + 2]);
    if (id >= face.translated.first)
        pos += face.translated.offset;
    else if (id >= face.shutter.first)
        pos += face.shutter.offset;
    pos -= face.origin.xyz;
    float z = dot(pos, face.forward.xyz);
    float2 xy = float2(dot(pos, face.right.xyz), dot(pos, face.up.xyz));
    return float4(xy * face.projection.zw + face.projection.xy * z, .003, z);
}
