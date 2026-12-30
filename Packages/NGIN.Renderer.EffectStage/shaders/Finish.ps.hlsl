Texture2D<float4> hdr:register(t1);
SamplerState linearClamp:register(s2);
Texture2D<float4> other:register(t3);
float3 SampleView(float2 uv,bool right)
{
    return right?other.SampleLevel(linearClamp,uv,0).rgb:hdr.SampleLevel(linearClamp,uv,0).rgb;
}
float4 main(float4 at:SV_Position,float2 uv:TEXCOORD0,float3 ray:TEXCOORD1,
            nointerpolation float4 eye:TEXCOORD2,nointerpolation float4 options:TEXCOORD3,
            nointerpolation float4 pane:TEXCOORD4,nointerpolation float4 dims:TEXCOORD5,
            nointerpolation float4 ortho:TEXCOORD6,nointerpolation float4 viewport:TEXCOORD7):SV_Target
{
    uv=(at.xy-viewport.xy)/viewport.zw;
    bool right=dims.w==2 && uv.x>=.5;
    if(dims.w==2)uv.x=frac(uv.x*2);
    float3 c=SampleView(uv,right);
    float2 stepUV=1/dims.xy;
    float3 blur=0;
    [unroll]for(int i=0;i<8;i++)
    {
        float2 off=float2(cos(.785398*i),sin(.785398*i))*stepUV;
        blur+=max(0,SampleView(uv+off*1.4,right)-.96);
        blur+=max(0,SampleView(uv+off*2.8,right)-1.16)*.4;
    }
    c+=blur*.019;
    c*=options.w*(1-.94*dot(uv-.5,uv-.5));
    float3 film=(c*(2.51*c+.03))/(c*(2.43*c+.59)+.14);
    float dither=frac(52.982*frac(dot(at.xy-viewport.xy,float2(.06711,.00584))));
    return float4(pow(saturate(film),1./2.2)+(dither-.5)/255,1);
}
