Texture2D<float4> textures[4096] : register(t2);
float4 main(nointerpolation uint material : TEXCOORD0) : SV_Target0
{
    return textures[NonUniformResourceIndex(material & 4095)].Load(int3(0,0,0));
}
