#include "Screen.hlsli"

float4 main(Screen i) : SV_Target0
{
    float2 p = i.uv - .5;
    float3 c = lerp(float3(.075,.067,.17),float3(.08,.38,.43),saturate(i.uv.y * 1.4));
    c += float3(.34,.28,.145) * exp(-4.4 * length(p * float2(.95,1)));
    c *= 1 - .58 * dot(p,p);
    float2 loc = i.position.xy / 40;
    uint2 key = uint2(loc);
    uint seed = key.x * 8263 + key.y * 6931;
    float2 star = float2((seed * 83) % 211, (seed * 47) % 191) / float2(211,191);
    float2 q = abs(frac(loc) - .1 - star * .8);
    float sparkle = saturate(1 - min(q.x*48+q.y*10,q.y*48+q.x*10));
    c += float3(.96,.80,.52) * sparkle * (seed % 7 == 0 ? 1 : .21);
    return float4(c,1);
}
