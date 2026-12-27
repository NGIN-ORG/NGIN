struct Surface
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 light : TEXCOORD1;
    nointerpolation float3 normal : TEXCOORD2;
    nointerpolation float3 tint : TEXCOORD3;
    nointerpolation float4 sunShadow : TEXCOORD4;
    nointerpolation float4 eyeDay : TEXCOORD5;
    nointerpolation uint material : TEXCOORD6;
    nointerpolation float3 lightRight : TEXCOORD7;
    nointerpolation float3 lightUp : TEXCOORD8;
};
