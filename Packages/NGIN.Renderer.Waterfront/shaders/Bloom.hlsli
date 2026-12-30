Texture2D<float4> source:register(t1);
SamplerState linearClamp:register(s2);
float3 Read(float2 uv)
{
    return source.SampleLevel(linearClamp,saturate(uv),0).rgb;
}
float4 Blur(float2 uv,float2 direction)
{
    uint w,h;
    source.GetDimensions(w,h);
    float2 axis=direction/float2(w,h);
    float3 result=Read(uv)*.12;
    float weight=.12;
    [unroll]for(int i=1;i<=8;i++)
    {
        float a=.12*exp(-i*i*.049);
        result+=a*(Read(uv+axis*i)+Read(uv-axis*i));
        weight+=2*a;
    }
    return float4(result/weight,1);
}
