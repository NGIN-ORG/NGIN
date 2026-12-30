#ifdef WORLD_TILE
bool CrownModel(uint model)
{
    return model==102 || model==104 || model==114 || model==118;
}
#endif

struct Pixel
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0; // Camera relative on tiled crowns until the pixel derivatives are taken.
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
    nointerpolation float4 camera : TEXCOORD4;
    nointerpolation float4 surface : TEXCOORD5;
    nointerpolation float4 emissionMetal : TEXCOORD6;
    float4 localWind : TEXCOORD7;
    Climate climate;
    nointerpolation float2 viewport : TEXCOORD13;
    nointerpolation float4 forwardTan : TEXCOORD14;
#ifdef WORLD_TILE
    float3 previous : TEXCOORD15;
#endif
};
