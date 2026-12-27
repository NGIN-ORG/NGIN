struct CameraSample
{
    row_major float4x4 objectToClip;
    float4 position;
};

StructuredBuffer<CameraSample> samples : register(t0);
RWStructuredBuffer<float4> clip : register(u1);

[numthreads(1, 1, 1)]
void main(uint id : SV_DispatchThreadID)
{
    clip[id] = mul(samples[id].objectToClip, samples[id].position);
}
