struct Quad
{
    float4 rect;
    float4 color;
    uint4 mask;
};

StructuredBuffer<Quad> quads : register(t0);

struct Output
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    nointerpolation float4 color : TEXCOORD1;
    nointerpolation uint2 mask : TEXCOORD2;
};

Output main(uint vertex : SV_VertexID, uint instance : SV_InstanceID)
{
    Quad q = quads[instance];
    Output o;
    o.uv = float2(vertex & 1, vertex >> 1);
    o.position = float4(q.rect.xy + q.rect.zw * o.uv, 0, 1);
    o.color = q.color;
    o.mask = q.mask.xy;
    return o;
}
