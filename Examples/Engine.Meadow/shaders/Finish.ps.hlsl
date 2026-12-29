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
    // With high indoor exposure, a step too small for the daylight
    // threshold can still span several dozen display levels. Integrate
    // the footprint of thin dark trim only where that contrast is high.
    if((uint(skyView.effects.w)&8u) && hi<.06)
    {
        float contrast=(hi-lo)/(.002+hi);
        float coverage=smoothstep(.26,.64,contrast);
        float3 neighbors=.25*(a0+a1+a2+a3);
        return lerp(c,neighbors,.50*coverage*(1-smoothstep(.03,.06,hi)));
    }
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

// A single-pass morphological alternative. Follow the strongest local
// step in both directions, estimate where the staircase ends, and blend
// across it only on the short end. Straight runs keep a sharp centre.
float3 Morphological(float2 uv, float2 stepSize)
{
    float3 c=Read(uv);
    float l=Luma(c);
    float4 adjacent=float4(Luma(Read(uv-float2(stepSize.x,0))),Luma(Read(uv+float2(stepSize.x,0))),
                           Luma(Read(uv-float2(0,stepSize.y))),Luma(Read(uv+float2(0,stepSize.y))));
    float4 contrast=abs(adjacent-l);
    float2 strongest=max(contrast.xz,contrast.yw);
    float threshold=max(strongest.x,strongest.y);
    if(threshold<max(.022,.14*l)) return c;
    float2 across=strongest.x>strongest.y ? float2(contrast.x>contrast.y?-1:1,0) :
                                            float2(0,contrast.z>contrast.w?-1:1);
    float2 along=across.yx*stepSize;
    across*=stepSize;
    float3 other=Read(uv+across);
    float signStep=sign(Luma(other)-l);
    float2 lengths=7;
    bool2 bends=false;
    [unroll] for(int side=0;side<2;++side)
    {
        float2 delta=along*(side==0?-1:1);
        [loop] for(int i=1;i<=6;++i)
        {
            float a=Luma(Read(uv+delta*i));
            float b=Luma(Read(uv+delta*i+across));
            if((b-a)*signStep<threshold*.45)
            {
                lengths[side]=i-.5;
                bends[side]=(a-l)*signStep>threshold*.45;
                break;
            }
        }
    }
    bool bend=lengths.x<lengths.y?bends.x:bends.y;
    float area=bend ? .5*abs(lengths.x-lengths.y)/(lengths.x+lengths.y) : 0;
    return lerp(c,other,area);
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
    if (skyView.effects.y==7) return float4(Read(uv),1);
    if (sizeDebug.w>=5 && depth.Load(int3(uv*sizeDebug.xy*eyeScale.w,0))==0) return float4(0,0,0,1);
    if (sizeDebug.w > 0) return float4(saturate(Read(uv)),1);
    // With --supersample the bilinear sample integrates four HDR samples
    // before applying exposure. Depth fetches still use the raster extent.
    float2 size = sizeDebug.xy * eyeScale.w;
    float3 c = Read(uv);
    [branch] if(skyView.effects.z>0)
    {
        float3 filtered=skyView.effects.z==1 ? FilterEdges(uv,1/sizeDebug.xy) : Morphological(uv,1/sizeDebug.xy);
        c=lerp(filtered,c,eyeScale.w>1?.68:0);
    }
    float grain = frac(52.982 * frac(dot(position.xy,float2(0.06711,0.00584))));
    c += Sunlight(eyeScale.xyz,ray,EyeDepth(int2(uv * size),int2(size)),grain);
    // Exposure is fixed across the view, including bright exterior
    // openings. Camera movement cannot pump the brightness of a room.
    c *= 0.94 * skyView.params.z;
    float3 film = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    [branch] if((uint(skyView.effects.w)&4u)!=0)
    {
        // Map the toe using luminance so low, coloured bounce keeps
        // its channel ratios. Exact black stays black. Rejoin the
        // original channel-wise shoulder before reaching daylight.
        float y=max(0,Luma(c));
        float gain=1+.42*(1-smoothstep(.01,.19,y));
        float t=y*gain;
        float slope=gain*(2.51*t+.03)/(t*(2.43*t+.59)+.14);
        float toe=1-smoothstep(.035,.22,max(c.r,max(c.g,c.b)));
        film=lerp(film,c*slope,toe);
    }
    float3 display = pow(saturate(film), 1 / 2.2);
    return float4(display + (grain - 0.5) / 255,1);
}
