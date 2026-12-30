#include "Screen.hlsli"
Texture2D<float4> source : register(t0);

float4 main(Screen i) : SV_Target0
{
    int2 p = int2(i.position.xy);
    float3 base = source.Load(int3(p,0)).rgb;
    float edge = 0;
    const int2 dirs[] = {int2(0,1), int2(1,0), int2(0,-1), int2(-1,0)};
    [unroll] for (int j = 0; j < 4; ++j)
    {
        float3 delta = source.Load(int3(p + dirs[j],0)).rgb - base;
        edge = max(edge,dot(delta,delta));
    }
    return float4(lerp(base, float3(.075,.055,.16), .75 * smoothstep(.02,.17,edge)),1);
}
