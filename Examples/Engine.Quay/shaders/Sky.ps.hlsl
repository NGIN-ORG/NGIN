#include "Dusk.hlsli"
float4 main(float4 position: SV_Position, float4 direction:TEXCOORD0): SV_Target0
{
    return float4(Sky(normalize(direction.xyz),direction.w),1);
}
