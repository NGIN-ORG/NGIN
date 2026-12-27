Texture2D<float4> image : register(t0);
SamplerState state : register(s1);
RWStructuredBuffer<float4> samples : register(u2);

[numthreads(1, 1, 1)]
void main()
{
    samples[0] = image.SampleLevel(state, float2(.5, .5), 0);
    samples[1] = image.SampleLevel(state, float2(.5, .5), 1.5);
    samples[2] = image.SampleLevel(state, float2(.5, .5), 9);
}
