#include "Display.hlsli"
#include "PostMeter.hlsli"

Texture2D<float4> viewTable : register(t6);
Texture2D<float4> lightMeter : register(t7);
Texture2D<float4> scatter : register(t8);

static const float3 Weights709 = float3(.2126,.7152,.0722);

float3 ViewTransform(float3 c, float tone)
{
    if (tone == 2 || tone == 3)
    {
        // Scene-linear Rec.709 to *encoded* sRGB. Two bilinear samples
        // interpolate a 64^3 cube packed as 64 adjacent blue slices.
        float3 p = saturate(log2(1 + c * 128) / 14) * 63;
        float slice = min(62, floor(p.b));
        float2 at = (p.rg + float2(slice * 64,0) + .5) / float2(4096,64);
        float3 a = viewTable.SampleLevel(linearClamp,at,0).rgb;
        float3 b = viewTable.SampleLevel(linearClamp,at + float2(1./64,0),0).rgb;
        return lerp(a,b,p.b-slice);
    }
    if (tone == 4)
    {
        // Khronos PBR Neutral, see NOTICE.md. Its output is display-linear.
        float black = min(c.r,min(c.g,c.b));
        c -= black < .08 ? black - 6.25*black*black : .04;
        float peak = max(c.r,max(c.g,c.b));
        if (peak > .76)
        {
            float mapped = 1 - .0576 / (peak - .52);
            c = lerp(mapped.xxx, c * (mapped / peak), rcp(1 + .15 * (peak-mapped)));
        }
        c = saturate(c);
        return lerp(12.92*c, 1.055*pow(c,1./2.4)-.055, step(.0031308,c));
    }
    float3 film = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    if (tone == 1)
    {
        float y = dot(c,Weights709);
        float gain = 1+.42*(1-smoothstep(.01,.19,y));
        float t = y*gain;
        float slope = gain*(2.51*t+.03)/(t*(2.43*t+.59)+.14);
        float toe = 1-smoothstep(.035,.22,max(c.r,max(c.g,c.b)));
        film = lerp(film,c*slope,toe);
    }
    return pow(saturate(film), 1 / 2.2);
}

float3 TestChart(float2 uv)
{
    float value = .18 * exp2(floor(uv.x*17)-8);
    int band = int(uv.y*7);
    if (band==0) return value.xxx;
    if (band==1) return value*float3(.12,1,.16);
    if (band==2) return value*float3(1,.32,.025);
    if (band==3) return value*float3(.03,.24,1);
    if (band==4) return value*float3(1,.03,.35);
    if (band==5) return .18 * exp2(uv.x*16-8);
    return uv.x < .5 ? 0 : .18;
}

float3 FalseColor(float y)
{
    float ev = log2(max(1.e-7,y)/.18);
    if (ev < -6) return float3(.12,.02,.28);
    if (ev < -3) return float3(.1,.34,.92);
    if (ev < -.25) return float3(.1,.76,.9);
    if (ev < .25) return float3(.28,.92,.35);
    if (ev < 2) return float3(.98,.86,.27);
    if (ev < 4) return float3(1,.44,.03);
    return float3(.92,.04,.08);
}

float3 MapDisplay(float3 scene,float2 uv,float exposure,DisplayVaryings post)
{
    float viewMode = post.config.w;
    float3 c = scene;
    [branch] if (viewMode == 3)
        c = TestChart(uv);
    else
    {
        if (post.grade.z > 0)
            c = PostBloom(c, scatter.SampleLevel(linearClamp,uv,0).rgb, post.grade.z);
        c *= exposure * PostExposure(lightMeter,post.config.z != 0);
    }
    c = max(0,c*post.config.y);
    if (viewMode == 2) return FalseColor(dot(c,Weights709));
    if (post.balance.w != 0) c *= post.balance.rgb;
    if (post.grade.x != 1)
    {
        float y = max(1.e-6,dot(c,Weights709));
        c *= pow(y/.18,post.grade.x-1);
    }
    if (post.grade.y != 1) c = max(0,lerp(dot(c,Weights709).xxx,c,post.grade.y));
    float2 d = uv-.5;
    c *= 1-post.grade.w*smoothstep(.035,.5,dot(d,d));
    float3 mapped = ViewTransform(c,post.config.x);
    if (viewMode == 1) mapped = PostHistogram(lightMeter,uv,mapped);
    return mapped;
}
