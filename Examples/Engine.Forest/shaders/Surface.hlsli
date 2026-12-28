struct Surface
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float4 light : TEXCOORD1;
    nointerpolation float3 normal : TEXCOORD2;
    float4 tint : TEXCOORD3;
    nointerpolation float4 sunShadow : TEXCOORD4;
    nointerpolation float4 eyeDay : TEXCOORD5;
    nointerpolation uint material : TEXCOORD6;
    nointerpolation float3 lightRight : TEXCOORD7;
    nointerpolation float3 lightUp : TEXCOORD8;
    nointerpolation float4 amber : TEXCOORD9;
    float4 canopy : TEXCOORD10; // Foliage coordinates, reciprocal viewport extent.
    nointerpolation float4 lamps[3] : TEXCOORD11;
    float4 previousTime : TEXCOORD14; // Previous clip X, Y, W and scene clock.
    float4 localLight : TEXCOORD15;
};
