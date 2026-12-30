#include "Frame.hlsli"
Texture2D<float4> art : register(t1);
Texture2D<float4> scene : register(t2);

float4 Mask(int2 p, int2 extent)
{
    return art.Load(int3(clamp(p, int2(0,0), extent - 1) + int2(0,5 * extent.y), 0));
}

float4 main(Screen i) : SV_Target0
{
    float2 size = i.camera.zw;
    int2 extent = int2(i.surface.yz);
    int2 q = int2(floor((i.position.xy - i.mapping.xy) / i.surface.x + i.mapping.zw));
    if (any(q < 0) || any(q >= int2(size))) return float4(.028,.057,.086,1);
    int2 p = q + int2(i.camera.xy);
    float3 c = scene.Load(int3(q,0)).rgb;
    float4 mask = Mask(p, extent);
    uint flags = uint(i.output.w);
    float3 n = (flags & 4) ? float3(0,0,1) : normalize(mask.xyz * 2 - 1);
    float3 fog = float3(1,.59,.19);
    [unroll] for (int j = 0; j < 4; ++j)
    {
        float4 lamp = i.lights[j];
        float2 delta = lamp.xy - p;
        float falloff = saturate(1 - length(delta) * lamp.z);
        if (falloff <= 0 || !lamp.w) continue;
        float visible = 1;
        if (!(flags & 2))
        {
            [unroll] for (int k = 1; k <= 8; ++k)
                visible *= 1 - .66 * Mask(int2(p + delta * ((k + .5)/9)), extent).a;
        }
        float facing = saturate(dot(n, normalize(float3(delta,22))));
        float3 tint = j ? fog : float3(.39,.91,.94);
        float haze = (j ? .35 : .23) * smoothstep(4,17,length(delta));
        c += tint * (lamp.w * visible * falloff * falloff) * (haze + mask.a * facing);
    }
    int2 front = int2(q.x + round(1.13 * i.camera.x), p.y + 6 * extent.y);
    float4 leaves = art.Load(int3(int2(front.x % extent.x, front.y),0));
    c = lerp(c, leaves.rgb, leaves.a);
    float2 edge = 2 * (q+.5) / size - 1;
    c *= 1.07 - dot(edge,edge)*.097;
    if ((flags & 1) && (p.x % 16 == 0 || p.y % 16 == 0)) c = lerp(c, float3(.86,1,.87), .23);
    return float4(c,1);
}
