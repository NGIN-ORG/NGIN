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
        // A cut amber with four facets, a bright bevel and a fine outer halo.
        float diamond = abs(uv.x)*1.68 + abs(uv.y);
        float bevel = 1-smoothstep(.018,.04,abs(diamond-.45));
        float ring = 1-smoothstep(.008,.025,abs(diamond-.64));
        float3 facet = uv.y > 0 ? (uv.x < 0 ? float3(4,2.4,.74) : float3(1.7,.45,.04))
                                : (uv.x < 0 ? float3(1.1,.22,.02) : float3(2.6,.89,.06));
        core = 1-smoothstep(.44,.47,diamond);
        float flare = exp(-abs(uv.x)*80-abs(uv.y)*6) + exp(-abs(uv.y)*90-abs(uv.x)*8);
        float3 light = tintKind.rgb * ((.53*glow + .33*ring)*(1-core) + .91*bevel);
        return float4(light + facet*core + float3(4,3.8,2.5)*flare, core);
    }
    return float4(tintKind.rgb*(glow*.52+core*3),core*.95);
}
