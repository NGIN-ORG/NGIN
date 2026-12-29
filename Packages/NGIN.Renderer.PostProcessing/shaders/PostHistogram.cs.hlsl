// Linear Rec.709 scene radiance before bloom, grading, UI or display mapping.
// The weights are fixed-point so scheduling cannot change the bin totals.
StructuredBuffer<float4> settings : register(t0);
Texture2D<float4> scene : register(t1);
SamplerState linearClamp : register(s2);
RWStructuredBuffer<uint> bins : register(u3);
groupshared uint counts[128];

[numthreads(16,8,1)]
void main(uint2 id : SV_DispatchThreadID, uint lane : SV_GroupIndex)
{
    counts[lane] = 0;
    GroupMemoryBarrierWithGroupSync();

    uint width, height;
    scene.GetDimensions(width,height);
    uint2 size = (uint2(width,height)+3)/4;
    if (all(id<size))
    {
        float2 uv = (float2(id)+.5)/float2(size);
        float2 stepUV = .25/float2(size);
        float2 across = float2(stepUV.x,-stepUV.y);
        // Four bilinear taps integrate the 4x4 footprint. Keep black
        // borders from forcing a dark scene to its maximum EV.
        float3 rgb = scene.SampleLevel(linearClamp,uv+stepUV,0).rgb;
        rgb += scene.SampleLevel(linearClamp,uv-stepUV,0).rgb;
        rgb += scene.SampleLevel(linearClamp,uv+across,0).rgb;
        rgb += scene.SampleLevel(linearClamp,uv-across,0).rgb;
        float luminance = .25*dot(rgb,float3(.2126,.7152,.0722));
        if (luminance>1e-7)
        {
            float2 centered = 2*uv-1;
            float importance = settings[2].y ? .1+.9*exp2(-3*dot(centered,centered)) : 1;
            uint weight = uint(round(128*importance));
            float ev = log2(luminance*settings[2].x/.18);
            float position = saturate((ev+12)/24)*127;
            uint low = min(126u,uint(position));
            // Split a vote between adjacent bins. A slow camera move
            // shouldn't make a flat wall jump a whole bin in one frame.
            uint fraction = uint(round((position-low)*weight));
            InterlockedAdd(counts[low],weight-fraction);
            InterlockedAdd(counts[low+1],fraction);
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (counts[lane]) InterlockedAdd(bins[lane],counts[lane]);
}
