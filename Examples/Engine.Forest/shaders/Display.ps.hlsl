Texture2D<float4> hdr : register(t0);
Texture2D<float> depth : register(t1);
SamplerState imageSampler : register(s2);
Texture2D<float4> glow : register(t3);

float4 SampleScene(float2 uv)
{
    return hdr.SampleLevel(imageSampler, uv, 0);
}

float Luma(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

float LinearDepth(float d)
{
    return 17.6 / (.1 + d * 175.9);
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    uint w, h;
    hdr.GetDimensions(w, h);
    float2 pixel = 1.0 / float2(w, h);
    float4 center = SampleScene(uv);
    float4 nw = SampleScene(uv - pixel);
    float4 ne = SampleScene(uv + pixel * float2(1, -1));
    float4 sw = SampleScene(uv + pixel * float2(-1, 1));
    float4 se = SampleScene(uv + pixel);
    // Measure contrast in perceptual space so shaded needles and grass
    // get the same edge treatment as highlights along the path.
    float4 l = sqrt(float4(Luma(nw.rgb), Luma(ne.rgb), Luma(sw.rgb), Luma(se.rgb)));
    float2 dir = float2(l.z + l.w - l.x - l.y, l.x + l.z - l.y - l.w);
    float reduce = max(dot(l, 0.03125), 0.0078125);
    dir = clamp(dir / (min(abs(dir.x),abs(dir.y)) + reduce), -6, 6) * pixel;
    float3 a = 0.5 * (SampleScene(uv - dir / 6).rgb + SampleScene(uv + dir / 6).rgb);
    float3 b = 0.5 * a + 0.25 * (SampleScene(uv - dir / 2).rgb + SampleScene(uv + dir / 2).rgb);
    float luma = sqrt(Luma(center.rgb));
    float low = min(luma, min(min(l.x, l.y), min(l.z, l.w)));
    float high = max(luma, max(max(l.x, l.y), max(l.z, l.w)));
    float3 aa = (Luma(b) < low * low || Luma(b) > high * high) ? a : b;
#ifdef TEMPORAL
    // History already smooths most pixels. Recover local detail lost to
    // reprojection without letting bright lanterns halo dark branches.
    float3 detail = center.rgb - .25 * (nw.rgb + ne.rgb + sw.rgb + se.rgb);
    float3 limit = .23 * center.rgb;
    float3 c = lerp(center.rgb, aa, .22 * smoothstep(.045,.18, high-low));
    c += clamp(.34 * detail, -limit, limit);
#else
    float3 c = lerp(center.rgb, aa, .95 * smoothstep(.018, .125, high - low));
#endif

    // Reconstruct linear distances from the reversed depth projection. Limit
    // contact darkening to nearby geometry, excluding the sky and silhouettes.
    int2 at = clamp(int2(uv * float2(w, h)), 0, int2(w, h) - 1);
    float z = LinearDepth(depth.Load(int3(at, 0)));
    float occ = 0;
    [unroll] for (int i = 0; i < 8; ++i)
    {
        float angle = 2.39996 * i;
        float radius = clamp(h * 0.32 / z, 2, 20) * (0.28 + i * 0.1);
        int2 location = clamp(at + int2(round(float2(cos(angle), sin(angle)) * radius)), 0, int2(w, h) - 1);
        float other = LinearDepth(depth.Load(int3(location, 0)));
        float delta = z - other;
        occ += smoothstep(0.03, 0.19, delta) * saturate(1 - delta / 1.3);
    }
    c *= 1 - occ * 0.078;
    // Average only the jittered sun shafts. Four bilinear taps around
    // the existing five samples smooth the noise without blurring bark.
    float inner = .2 * (center.a + nw.a + ne.a + sw.a + se.a);
    float2 u = pixel * float2(1.5,.5);
    float2 v = pixel * float2(-.5,1.5);
    float outer = .25 * (SampleScene(uv+u).a + SampleScene(uv-u).a + SampleScene(uv+v).a + SampleScene(uv-v).a);
    c += float3(3.35,2.17,.92) * (1 - lerp(inner, outer, .72));
    c += glow.SampleLevel(imageSampler, uv, 0).rgb * .17;
    float2 corner = uv * 2 - 1;
    c *= 0.95 - 0.075 * dot(corner, corner);
    // White-preserving shoulder plus a soft toe and sRGB display encoding.
    c = max(c - 0.008, 0);
#ifdef SC_RGB
    float3 highlights = max(c - 1, 0);
#endif
    c = (c * (1.72 * c + 0.13)) / (c * (1.57 * c + 0.75) + 0.16);
    c = lerp(Luma(c).xxx, c, 1.045);
#ifdef SC_RGB
    // Linear Rec.709, 80 nits per unit. Reserve 200 nits for the SDR
    // range and roll brighter channels toward a 640-nit maximum.
    return float4(2.5 * saturate(c) + 5.5 * highlights / (4 + highlights), 1);
#else
    return float4(pow(saturate(c), 1 / 2.2), 1);
#endif
}
