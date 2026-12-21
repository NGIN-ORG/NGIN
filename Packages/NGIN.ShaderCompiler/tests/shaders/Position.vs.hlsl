StructuredBuffer<float4> positions : register(t0);

float4 main(uint id : SV_VertexID) : SV_Position
{
    return positions[id];
}
