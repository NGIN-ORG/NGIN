#include "Daylight.hlsli"

Texture2D<float4> hdr : register(t1);
SamplerState linearClamp : register(s2);
Texture2D<float> depth : register(t3);
Texture2D<float> shadowMap : register(t4);

float Luma(float3 c)
{
    return dot(c, float3(0.2126,0.7152,0.0722));
}

float3 Read(float2 uv)
{
    return hdr.SampleLevel(linearClamp,uv,0).rgb;
}

float3 FilterEdges(float2 uv, float2 stepSize)
{
    float3 c = Read(uv);
    float3 a0 = Read(uv - stepSize);
    float3 a1 = Read(uv + float2(stepSize.x, -stepSize.y));
    float3 a2 = Read(uv + float2(-stepSize.x, stepSize.y));
    float3 a3 = Read(uv + stepSize);
    float nw = Luma(a0), ne = Luma(a1), sw = Luma(a2), se = Luma(a3);
    float lo = min(Luma(c),min(min(nw,ne),min(sw,se)));
    float hi = max(Luma(c),max(max(nw,ne),max(sw,se)));
    if (hi - lo < max(0.028, hi * 0.18)) return c;
    float2 edge = float2(sw + se - nw - ne, nw + sw - ne - se);
    float support = 0.02 + (nw + ne + sw + se) * 0.034;
    float2 axis = clamp(edge / (min(abs(edge.x),abs(edge.y)) + support), -4, 4) * stepSize;
    float3 a = (Read(uv - axis * 0.16667) + Read(uv + axis * 0.16667)) * 0.5;
    float3 b = (Read(uv - axis * 0.5) + Read(uv + axis * 0.5)) * 0.25 + a * 0.5;
    float3 filtered = lerp(c, Luma(b) < lo || Luma(b) > hi ? a : b, 0.77);
    // Isolated bright/dark samples on subpixel blades have no dominant
    // edge direction. Reduce those outliers without blurring a continuous edge.
    float3 neighborhood = 0.25 * (a0 + a1 + a2 + a3);
    float outlier = saturate(abs(Luma(c)-Luma(neighborhood)) / max(0.001,hi-lo));
    return lerp(filtered,neighborhood,0.44 * outlier * outlier);
}

float EyeDepth(int2 pixel, int2 size)
{
    return 0.045 / max(depth.Load(int3(clamp(pixel,0,size-1),0)),0.00001);
}

// Opposed pairs of depth samples estimate contact darkening. Planar slopes
// cancel. Limit each contribution in metres to avoid distant silhouette halos.
float Contact(float2 uv, float2 size, float tanHalf)
{
    int2 at = int2(uv * size);
    float z = EyeDepth(at, int2(size));
    if (z > 165) return 1;
    float scale = 2 * tanHalf * z / size.y;
    float radius = clamp(0.105 / max(0.0001,scale), 1.5, 14);
    float blocked = 0;
    [unroll] for (int i = 0; i < 4; ++i)
    {
        float angle = 2.39996 * i;
        float len = radius * (0.35 + i * 0.21);
        int2 d = int2(round(float2(cos(angle),sin(angle)) * len));
        float a = z - EyeDepth(at + d, int2(size));
        float b = z - EyeDepth(at - d, int2(size));
        float pair = clamp(a,-0.24,0.24) + clamp(b,-0.24,0.24);
        blocked += saturate(pair / (len * scale + 0.003) - 0.1) *
                   saturate(1 - max(abs(a),abs(b)) / 0.38);
    }
    float result=1-.11*blocked;
    if(skyView.weather.w<.5) return result;
    // At cliff scale keep the opposing slopes, but increase the reach
    // with range. Reject isolated silhouettes and unrelated background.
    float horizon=0;
    float span=clamp(z*.047,.36,3.8);
    [unroll] for(int j=0;j<6;++j)
    {
        float angle=2.39996*j+.43;
        float distance=clamp(span*(.3+.14*j)/scale,1.8,46);
        int2 delta=int2(round(float2(cos(angle),sin(angle))*distance));
        float2 h=z-float2(EyeDepth(at+delta,int2(size)),EyeDepth(at-delta,int2(size)));
        float2 slope=h*rsqrt(h*h+distance*distance*scale*scale);
        slope*=1-smoothstep(span,span*2.35,abs(h));
        horizon+=max(0,slope.x+slope.y-.12);
    }
    return result*(1-min(.5,horizon*.081)*(1-smoothstep(105,165,z)));
}

// Integrate a short sunlight path below the crowns. The same depth atlas
// that shadows the trail blocks the contribution of the canopy to each ray.
float3 Sunlight(float3 eye, float3 ray, float z, float dither)
{
    uint width, height;
    shadowMap.GetDimensions(width,height);
    float distance = min(28, z * length(ray));
    ray = normalize(ray);
    float3 start = SunProjection(eye,Sun,skyView.shadow,width,skyView.cascades.y);
    float3 span = SunProjection(eye + ray * distance,Sun,skyView.shadow,width,skyView.cascades.y) - start;
    float visible = 0;
    [unroll] for (int i = 0; i < 10; ++i)
    {
        float3 p = start + span * ((i + dither) * 0.1);
        float2 uv = p.xy * float2(0.5,-0.5) + 0.5;
        int2 ix = clamp(int2(uv * width),0,int(width)-1);
        visible += step(p.z,shadowMap.Load(int3(ix,0))) *
                   saturate(8 * (1 - max(abs(p.x),abs(p.y))));
    }
    float cosine = saturate(dot(ray,Sun));
    float phase = 0.00055 + 0.0026 * pow(cosine,5);
    return SunlightColor() * (distance * 0.048 * phase * visible) * (1-0.8*skyView.weather.x) * skyView.weather.y;
}

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0,
            nointerpolation float4 sizeDebug : TEXCOORD1,
            nointerpolation float4 eyeScale : TEXCOORD2, float3 ray : TEXCOORD3, nointerpolation Climate climate) : SV_Target0
{
    skyView = FromClimate(climate);
    if (sizeDebug.w>=5 && depth.Load(int3(uv*sizeDebug.xy*eyeScale.w,0))==0) return float4(0,0,0,1);
    if (sizeDebug.w > 0) return float4(saturate(Read(uv)),1);
    // With --supersample the bilinear sample integrates four HDR samples
    // before applying exposure. Depth fetches still use the raster extent.
    float2 size = sizeDebug.xy * eyeScale.w;
    float3 c = lerp(FilterEdges(uv, 1 / sizeDebug.xy),Read(uv),eyeScale.w > 1 ? 0.68 : 0);
    c *= Contact(uv, size, sizeDebug.z);
    float grain = frac(52.982 * frac(dot(position.xy,float2(0.06711,0.00584))));
    c += Sunlight(eyeScale.xyz,ray,EyeDepth(int2(uv * size),int2(size)),grain);
    // Fixed exposure and a soft shoulder. Preserve hue in deep shadows.
    c *= 0.94 * skyView.params.z;
    float3 film = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    float3 display = pow(saturate(film), 1 / 2.2);
    return float4(display + (grain - 0.5) / 255,1);
}
