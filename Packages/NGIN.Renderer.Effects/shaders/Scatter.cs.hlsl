#include "Birth.hlsli"
#include "Particle.hlsli"
StructuredBuffer<uint> ranks : register(t2);
StructuredBuffer<uint> offsets : register(t3);
RWStructuredBuffer<SampleData> output : register(u4);
float3 At(Birth b,float t)
{
    return b.originTick.xyz+b.velocityLife.xyz*t-float3(0,b.gravity*.5*t*t,0);
}
[numthreads(256,1,1)]
void main(uint id:SV_DispatchThreadID,uint group:SV_GroupID)
{
    uint4 info=dispatchInfo[0];
    if(id>=info.y)return;
    uint rank=ranks[id];
    if(!rank)return;
    uint index=offsets[group]+rank-1;
    if(index>=info.z)return;
    Birth b=source[id];
    float age=float(info.x-uint(b.originTick.w));
    float t=(age+.5)/b.velocityLife.w;
    float q=t<b.peak?t/b.peak:(1-t)/(1-b.peak);
    SampleData s;
    s.positionSize=float4(At(b,age/60),b.colorSize.w);
    s.endAge=float4(At(b,max(0,age-1)/60),t);
    s.colorOpacity=float4(b.colorSize.xyz,b.gain*q*q*(3-2*q));
    s.shape=1;s.variation=b.variation;s.light=1;s.bend=0;
    output[index]=s;
}
