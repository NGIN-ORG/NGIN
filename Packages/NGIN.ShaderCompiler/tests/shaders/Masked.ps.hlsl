Texture2D<float4> image : register(t2);
SamplerState imageSampler : register(s3);

float4 main(float4 pos : SV_Position) : SV_Target0
{
    float4 color = image.SampleLevel(imageSampler, pos.xy * 0.01, 0);
    clip(color.a - 0.5);
    return color;
}
