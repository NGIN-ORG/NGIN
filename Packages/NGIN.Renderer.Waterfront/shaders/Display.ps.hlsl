Texture2D<float4> hdr:register(t1);
Texture2D<float> depth:register(t2);
SamplerState linearClamp:register(s3);
Texture2D<float4> bloom:register(t4);
#include "../../NGIN.Renderer.PostProcessing/shaders/Color.hlsli"
float3 Read(float2 uv)
{
    return hdr.SampleLevel(linearClamp,saturate(uv),0).rgb;
}
float ViewZ(int2 ij,int2 dims)
{
    return .04/max(.00001,depth.Load(int3(clamp(ij,0,dims-1),0)));
}
float4 main(float4 screen:SV_Position,float3 sampleAt:TEXCOORD0,nointerpolation DisplayVaryings post,
            nointerpolation float4 viewport:TEXCOORD1):SV_Target0
{
    screen.xy-=viewport.xy;
    float2 uv=screen.xy/viewport.zw;
    uint w,h;
    hdr.GetDimensions(w,h);
    int2 dim=int2(w,h);
    float2 pixel=1.0/float2(w,h);
    float3 color=Read(uv);
    float3 mean=Read(uv+pixel*float2(.61,.61))+Read(uv+pixel*float2(-.61,.61));
    mean+=Read(uv+pixel*float2(.61,-.61))+Read(uv-pixel*.61);
    color=lerp(color,mean*.25,.30);
    float z=ViewZ(int2(screen.xy),dim);
    float contact=0;
    [unroll]for(int i=0;i<16;++i)
    {
        float r=(i+.5)/16.f;
        float2 dir=float2(sin(i*2.39996),cos(i*2.39996));
        float2 offset=dir*(1+r*min(36,h*.18/max(.41,z)));
        float diff=z-ViewZ(int2(screen.xy+offset),dim);
        contact+=smoothstep(.004+.024*r,.027+.115*r,diff)*(1-smoothstep(.22,.62,diff));
    }
    color*=1-contact*(.91/16);
    float base=sampleAt.z*.833;
    if(post.config.x==0)
    {
        if(post.grade.z==0) color+=bloom.SampleLevel(linearClamp,uv,0).rgb*.134;
        float2 d=uv-.5;
        if(post.grade.w==0) color*=1-.67*dot(d,d);
        color=lerp(color,dot(color,Weights709),.079);
    }
    float3 film=MapDisplay(color,uv,base,post);
    float grain=frac(52.982*frac(dot(screen.xy,float2(.06711,.00584))));
    return float4(film+(grain-.5)/255,1);
}
