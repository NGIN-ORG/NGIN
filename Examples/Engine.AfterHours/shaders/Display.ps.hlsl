Texture2D<float4> hdr:register(t1);
SamplerState linearClamp:register(s2);
#include "../../../Packages/NGIN.Renderer.PostProcessing/shaders/Color.hlsli"
float4 main(float4 screen:SV_Position,float2 uv:TEXCOORD0,nointerpolation DisplayVaryings post):SV_Target0
{
    float3 c=hdr.SampleLevel(linearClamp,uv,0).rgb;
    // Stabilise subpixel highlights without feeding previous frames
    // into the display. Compress the neighbourhood before averaging.
    uint width,height;
    hdr.GetDimensions(width,height);
    float2 stepUV=1./float2(width,height);
    float3 mean=0;
    float weight=0;
    [unroll] for(int i=0;i<4;i++)
    {
        float2 tap=uv+float2(i&1?1:-1,i&2?1:-1)*.65*stepUV;
        float3 v=hdr.SampleLevel(linearClamp,tap,0).rgb;
        float w=rcp(.3+dot(v,Weights709));
        mean+=w*v;
        weight+=w;
    }
    mean/=weight;
    float y=dot(c,Weights709);
    float delta=abs(dot(mean,Weights709)-y);
    float mixFactor=.17+.53*saturate(delta/(.025+y*.65));
    if(post.config.w==0) c=lerp(c,mean,mixFactor);
    float3 film=MapDisplay(c,uv,1,post);
    float dither=frac(52.982*frac(dot(screen.xy,float2(.06711,.00584))));
    return float4(film+(dither-.5)/255,1);
}
