Texture2D<float4> images[2] : register(t0);
SamplerState surfaceSampler : register(s2);

float4 vs(uint id : SV_VertexID) : SV_Position
{
    return float4(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0, 0.5, 1.0);
}

float4 ps(float4 position : SV_Position) : SV_Target
{
    uint index = NonUniformResourceIndex(uint(position.x) & 1);
    return images[index].SampleLevel(surfaceSampler, float2(position.x * 0.25, 0.5), 0.0);
}
