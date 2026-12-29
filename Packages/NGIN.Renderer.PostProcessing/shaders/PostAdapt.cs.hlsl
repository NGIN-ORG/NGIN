StructuredBuffer<float4> settings : register(t0);
RWStructuredBuffer<uint> bins : register(u1);
RWTexture2D<float4> meter : register(u2);

groupshared uint prefix[128];
groupshared uint peak[128];
groupshared float moment[128];
groupshared float2 exposure;

// Travel at a constant number of stops per second until half a stop
// remains, then transition to an exponential with matching derivative.
// Split the time at that boundary, even when one frame crosses it.
float Adapt(float previous,float target)
{
    float4 motion = settings[1];
    float speed = target<previous ? motion.y : motion.z;
    float distanceEV = max(0,abs(target-previous)-motion.w);
    float linearTime = max(0,distanceEV-.5)/speed;
    float remaining = motion.x<=linearTime ? distanceEV-motion.x*speed :
                      min(.5,distanceEV)*exp(-2*speed*(motion.x-linearTime));
    return previous+sign(target-previous)*(distanceEV-remaining);
}

[numthreads(128,1,1)]
void main(uint lane : SV_GroupIndex)
{
    uint count = bins[lane];
    prefix[lane] = peak[lane] = count;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stepSize=1;stepSize<128;stepSize*=2)
    {
        uint sum = prefix[lane];
        if (lane>=stepSize) sum += prefix[lane-stepSize];
        GroupMemoryBarrierWithGroupSync();
        prefix[lane] = sum;
        GroupMemoryBarrierWithGroupSync();
    }

    // Clip the contribution of the bins that straddle the two requested
    // percentiles. Dropping whole bins can drop every sample on a flat wall.
    float4 limits = settings[0];
    float2 trim = prefix[127]*limits.xy;
    float retained = max(0,min(float(prefix[lane]),trim.y)-max(float(prefix[lane]-count),trim.x));
    moment[lane] = retained*(lane*(24./127.)-12);
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint offset=64;offset>0;offset/=2)
    {
        if (lane<offset)
        {
            moment[lane] += moment[lane+offset];
            peak[lane] = max(peak[lane],peak[lane+offset]);
        }
        GroupMemoryBarrierWithGroupSync();
    }

    if (lane==0)
    {
        bool reset = settings[2].z!=0;
        float mode = settings[2].w;
        float previous = reset ? 0 : asfloat(bins[128]);
        previous = clamp(previous,limits.z,limits.w);
        float target = trim.y>trim.x ? -moment[0]/(trim.y-trim.x) : previous;
        target = clamp(target,limits.z,limits.w);
        float current = mode==0 ? 0 : reset ? target : mode==2 ? previous : Adapt(previous,target);
        bins[128] = asuint(current);
        exposure = float2(current,target);
    }
    GroupMemoryBarrierWithGroupSync();
    meter[uint2(lane,0)] = float4(exposure,float2(count,retained)/max(1u,peak[0]));
}
