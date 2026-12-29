struct Translation
{
    float3 offset;
    uint first;
};
struct LocalFace
{
    float4 origin, right, up, forward, projection;
    Translation shutter, translated;
};
StructuredBuffer<float> localPositions : register(t0);
StructuredBuffer<LocalFace> localFace : register(t1);

float4 main(uint id : SV_VertexID) : SV_Position
{
    LocalFace face = localFace[0];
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
