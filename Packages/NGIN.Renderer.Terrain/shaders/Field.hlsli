#include "Daylight.hlsli"

struct GrassPixel
{
    float4 position : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
    nointerpolation float4 mask : TEXCOORD4;
    float3 previous : TEXCOORD5;
    nointerpolation float2 viewport : TEXCOORD6;
    nointerpolation float3 overlay : TEXCOORD7;
    Climate climate;
};
