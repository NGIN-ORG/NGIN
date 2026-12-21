StructuredBuffer<float4> instances : register(t0);
StructuredBuffer<uint> visible : register(t1);

float4 main(uint vertex : SV_VertexID, uint instance : SV_InstanceID) : SV_Position
{
    float4 box = instances[visible[instance]];
    float2 corner = float2(vertex & 1, (vertex >> 1) & 1) * 2 - 1;
    return float4(box.xy + corner * box.zw, 0.5, 1);
}
