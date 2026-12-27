float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0, nointerpolation float4 tintKind : TEXCOORD1) : SV_Target0
{
    float r2 = dot(uv,uv);
    clip(1-r2);
    if (tintKind.w == 1)
    {
        float3 n = float3(uv,sqrt(saturate(1-r2)));
        float lit = saturate(dot(n,float3(-.48,.78,.4)));
        return float4(tintKind.rgb*(.25+lit*1.4) + pow(lit,26)*2,1);
    }
    float glow = exp(-r2*5.7);
    float core = smoothstep(.032,.014,r2);
    if (tintKind.w == 2)
    {
        float diamond = abs(uv.x)*1.4 + abs(uv.y);
        core = 1-smoothstep(.36,.39,diamond);
        glow += (1-smoothstep(.012,.024,abs(diamond-.63))) * .5;
    }
    return float4(tintKind.rgb*(glow*.52+core*3),core*.95);
}
