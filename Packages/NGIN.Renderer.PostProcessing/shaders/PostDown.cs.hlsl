Texture2D<float4> radiance : register(t0);
SamplerState linearClamp : register(s1);
RWTexture2D<float4> reduced : register(u2);

// Keep even dim light in the pyramid. The final mix redistributes
// radiance instead of adding a second copy of bright highlights.
[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    uint width,height;
    reduced.GetDimensions(width,height);
    if (any(id>=uint2(width,height))) return;
    float2 uv = (float2(id)+.5)/float2(width,height);
    float2 stepUV = .25/float2(width,height);
    float2 across = float2(stepUV.x,-stepUV.y);
    float3 sum = radiance.SampleLevel(linearClamp,uv+stepUV,0).rgb;
    sum += radiance.SampleLevel(linearClamp,uv-stepUV,0).rgb;
    sum += radiance.SampleLevel(linearClamp,uv+across,0).rgb;
    sum += radiance.SampleLevel(linearClamp,uv-across,0).rgb;
    reduced[id] = float4(max(0,sum*.25),1);
}
