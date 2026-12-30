struct Birth
{
    float4 originTick, velocityLife, colorSize;
    float gravity, gain, peak, variation;
};
StructuredBuffer<uint4> dispatchInfo : register(t0); // tick, requests, max visible, groups
StructuredBuffer<Birth> source : register(t1);
