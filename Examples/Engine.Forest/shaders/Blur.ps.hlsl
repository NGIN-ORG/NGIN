Texture2D<float4> horizontal : register(t0);
SamplerState imageSampler : register(s1);

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target0
{
    uint w, h;
    horizontal.GetDimensions(w,h);
    float3 c = horizontal.SampleLevel(imageSampler,uv,0).rgb * 5;
    [unroll] for (int i = 1; i <= 4; ++i)
    {
        float2 offset = float2(0,float(i)/h);
        c += (horizontal.SampleLevel(imageSampler,uv+offset,0).rgb +
              horizontal.SampleLevel(imageSampler,uv-offset,0).rgb) * (5-i);
    }
    return float4(c * .04, 1);
}
