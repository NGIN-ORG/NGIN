struct RiverPixel
{
    float4 position : SV_Position;
    float3 ray : TEXCOORD0;
    nointerpolation float4 right : TEXCOORD1;
    nointerpolation float4 up : TEXCOORD2;
    nointerpolation float3 forward : TEXCOORD3;
    nointerpolation float4 eyeTime : TEXCOORD4;
    nointerpolation float2 jitter : TEXCOORD5;
};
