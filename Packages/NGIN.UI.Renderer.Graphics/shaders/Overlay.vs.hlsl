struct Vertex
{
    float x;
    float y;
    float u;
    float v;
    uint color;
};

#ifdef __spirv__
[[vk::binding(0, 0)]]
#endif
StructuredBuffer<Vertex> vertices : register(t0);

struct Output
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
};

Output main(uint id : SV_VertexID)
{
    Vertex vertex = vertices[id];
    Output result;
    result.position = float4(vertex.x, vertex.y, 0.0, 1.0);
    result.uv = float2(vertex.u, vertex.v);
    result.color = float4((vertex.color >> uint4(0, 8, 16, 24)) & 255) / 255.0;
    return result;
}
