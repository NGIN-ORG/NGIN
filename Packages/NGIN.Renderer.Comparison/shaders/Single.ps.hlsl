#include "Screen.hlsli"
Texture2D<float4> image : register(t0);

float4 main(Screen i, nointerpolation float4 viewport : TEXCOORD1) : SV_Target0
{
    float2 p = viewport.z > 0 ? i.position.xy - viewport.xy : i.uv * float2(512, 576);
    return image.Load(int3(p, 0));
}
