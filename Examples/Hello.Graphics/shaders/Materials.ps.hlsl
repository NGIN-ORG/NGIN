Texture2D<float4> materials[4096] : register(t0);

float4 main(float4 position : SV_Position) : SV_Target0
{
    uint id = uint(position.y) * 64 + uint(position.x);
    return materials[NonUniformResourceIndex(id)].Load(int3(0, 0, 0));
}
