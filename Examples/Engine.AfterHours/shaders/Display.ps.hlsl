Texture2D<float4> hdr:register(t1);
SamplerState linearClamp:register(s2);
#include "../../../Packages/NGIN.Renderer.PostProcessing/shaders/Color.hlsli"
#include "../../../Packages/NGIN.Renderer.PostProcessing/shaders/Antialias.hlsli"
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0,nointerpolation float aa:TEXCOORD1,
            nointerpolation DisplayVaryings post):SV_Target0
{
    float3 c=hdr.SampleLevel(linearClamp,uv,0).rgb;
    [branch] if(aa==1 && post.config.w==0)
        c=SpatialAA(uv,c,post.config.y*PostExposure(lightMeter,post.config.z!=0));
    float3 film=MapDisplay(c,uv,1,post);
    float dither=frac(52.982*frac(dot(screen.xy,float2(.06711,.00584))));
    return float4(film+(dither-.5)/255,1);
}
