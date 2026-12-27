StructuredBuffer<float4> positions : register(t0);

float4 main(uint index : SV_VertexID) : SV_Position
{
    const uint page = index >> 17;
    float4 vertex = positions[index & 131071];
    if (page < 256)
        vertex.xy -= float2(page % 16, page / 16) * 128;
    const float extent = page < 256 ? 128 : 2048;
    return float4(vertex.xy * float2(2, -2) / extent + float2(-1, 1), vertex.z, 1);
}
