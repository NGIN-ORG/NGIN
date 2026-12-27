struct Surface
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 light : TEXCOORD1;
    nointerpolation float3 normal : TEXCOORD2;
    float3 tint : TEXCOORD3;
    nointerpolation float4 sunShadow : TEXCOORD4;
    nointerpolation float4 eyeDay : TEXCOORD5;
    nointerpolation uint material : TEXCOORD6;
    nointerpolation float3 lightRight : TEXCOORD7;
    nointerpolation float3 lightUp : TEXCOORD8;
    nointerpolation float4 amber : TEXCOORD9;
    float2 canopy : TEXCOORD10;
    nointerpolation float4 lamps[3] : TEXCOORD11;
    nointerpolation float seconds : TEXCOORD14;
    float2 localLight : TEXCOORD15;
};
