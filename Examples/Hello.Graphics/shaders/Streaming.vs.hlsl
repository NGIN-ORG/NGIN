StructuredBuffer<uint4> entries : register(t0);

struct Surface
{
    float4 position : SV_Position;
    nointerpolation uint4 ids : TEXCOORD0;
};

Surface main(uint id : SV_VertexID)
{
    Surface output;
    output.position = float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0.5, 1);
    output.ids = uint4(entries[0].x, entries[1].x, entries[2].x, entries[3].x);
    return output;
}
