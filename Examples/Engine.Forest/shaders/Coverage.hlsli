// R/G contain hardwood light and opacity, B/A carry the same pair for pine.
Texture2D<float4> leafMask : register(t6);
SamplerState leafSampler : register(s7);

float LeafCoverage(float2 uv, uint kind, float threshold = .5)
{
    float2 dx = ddx(uv), dy = ddy(uv);
    if (kind == 17)
    {
        // Split a triangular tuft into narrow blades, curving away from
        // the midrib. Stop cutting holes below the screen-space limit.
        float y = saturate(uv.y);
        float width = max(.01, 1 - y * .74);
        float across = (uv.x - .5) / width;
        float edge = across + y * (.18 - .33*y + .17*sin(across * 6.4 + y));
        float stripe = edge * 6.2 + .5;
        float blade = floor(stripe);
        float tip = .99 - .067*abs(blade) - .37*frac(blade * .618);
        float t = saturate(y / tip);
        float fibre = abs(frac(stripe) - .5);
        float mask = .41 * (1 - t*t) - fibre - max(0,y-tip);
        float filterWidth = 6.2 * (abs(dx.x) + abs(dy.x)) / width;
        clip(mask + smoothstep(.65,1.82,filterWidth)*.83);
        return lerp(.62,1.32,t) * (.78 + .55*frac(blade*.37) + .22*fibre);
    }
    if (kind != 2 && kind != 16) return 1;
    float4 values = leafMask.SampleGrad(leafSampler, uv, dx, dy);
    float2 pair = kind == 16 ? values.ba : values.rg;
    clip(pair.y - threshold);
    return .39 + pair.x * .98;
}
