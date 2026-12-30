struct View
{
    float4 eyeTime, forwardTan, rightAspect, upOrtho, pane, sun, depth, size;
};
struct SampleData
{
    float4 positionSize, endAge, colorOpacity;
    float shape, variation, light, bend;
};
struct Varyings
{
    float4 clip : SV_Position;
    float3 world : TEXCOORD0;
    float3 uvDepth : TEXCOORD1;
    nointerpolation float4 rgba : TEXCOORD2;
    nointerpolation float4 info : TEXCOORD3;
    nointerpolation float3 viewPos : TEXCOORD4;
    nointerpolation float4 pane : TEXCOORD5;
    nointerpolation float4 screen : TEXCOORD6;
    nointerpolation float2 linearDepth : TEXCOORD8;
    nointerpolation float2 variationAge : TEXCOORD7;
};
