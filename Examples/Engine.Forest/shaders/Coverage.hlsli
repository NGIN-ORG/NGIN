// R/G contain hardwood light and opacity, B/A carry the same pair for pine.
Texture2D<float4> leafMask : register(t6);
SamplerState leafSampler : register(s7);

float LeafCoverage(float2 uv, uint kind)
{
    float2 dx = ddx(uv), dy = ddy(uv);
    if (kind == 17)
    {
        // Split a triangular tuft into narrow blades, curving away from
        // the midrib. Stop cutting holes below the screen-space limit.
        float edge = uv.x + sin(uv.y * 3.1 + uv.x * 2.4) * uv.y * .21;
        float fibre = abs(frac(edge * 5 + uv.y*.19) - .5);
        float filterWidth = 5 * (abs(dx.x) + abs(dy.x));
        clip(fibre + smoothstep(.19,.62,filterWidth)*.36 - .14);
        return .72 + .6*fibre;
    }
    if (kind != 2 && kind != 16) return 1;
    float4 values = leafMask.SampleGrad(leafSampler, uv, dx, dy);
    float2 pair = kind == 16 ? values.ba : values.rg;
    clip(pair.y - .5);
    return .39 + pair.x * .98;
}
