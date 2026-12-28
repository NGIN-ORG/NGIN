// R/G contain hardwood light and opacity, B/A carry the same pair for pine.
Texture2D<float4> leafMask : register(t6);
SamplerState leafSampler : register(s7);

float LeafCoverage(float2 uv, uint kind, float threshold = .5)
{
    float2 dx = ddx(uv), dy = ddy(uv);
    if (kind == 17)
    {
        // Trace eight independent tapered blades within the tuft. They
        // cross and splay at different heights, including in shadow maps.
        float y = saturate(uv.y);
        float x = uv.x - .5;
        float w = abs(dx.x) + abs(dy.x) + .25*(abs(dx.y) + abs(dy.y));
        float4 t = saturate(y / float4(.51,.68,.89,.73));
        float4 s = saturate(y / float4(.97,.64,.78,.42));
        float4 a = float4(-.29,-.18,-.087,-.046) + t * (float4(.17,-.05,-.13,.14) + t*float4(-.104,.097,.18,-.04));
        float4 b = float4(.042,.083,.167,.23) + s * (float4(-.26,.28,-.04,.21) + s*float4(.21,-.18,-.07,-.19));
        float4 ma = (.035 + min(.035,w*.24)) * (1-t*t) - abs(x-a);
        float4 mb = (.032 + min(.032,w*.24)) * (1-s*s) - abs(x-b);
        float4 both = max(ma,mb);
        float mask = max(max(both.x,both.y),max(both.z,both.w));
        float filterWidth = smoothstep(.124,.36,w);
        clip(lerp(mask, .28 - abs(x) - .11*y, filterWidth) - .00005);
        float shade = dot(step(0,ma), float4(.15,-.13,.27,-.11)) + dot(step(0,mb),float4(-.1,.12,-.14,.24));
        return (.71 + .67*y) * (1 + shade*(1-filterWidth));
    }
    if (kind != 2 && kind != 16) return 1;
    float4 values = leafMask.SampleGrad(leafSampler, uv, dx, dy);
    float2 pair = kind == 16 ? values.ba : values.rg;
    clip(pair.y - threshold);
    return .39 + pair.x * .98;
}
