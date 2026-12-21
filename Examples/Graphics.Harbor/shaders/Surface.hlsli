struct Varyings
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float3 tint : TEXCOORD3;
    nointerpolation uint material : TEXCOORD4;
    float3 light : TEXCOORD5;
    nointerpolation float4 sunShadow : TEXCOORD6;
    nointerpolation float4 eyeTime : TEXCOORD7;
    nointerpolation float2 pixelSize : TEXCOORD8;
};
