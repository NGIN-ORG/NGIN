Texture2D<float4> fine : register(t0);
SamplerState linearClamp : register(s1);
RWTexture2D<float4> combined : register(u2);
Texture2D<float4> coarse : register(t3);

[numthreads(8,8,1)]
void main(uint2 id : SV_DispatchThreadID)
{
    uint width,height;
    fine.GetDimensions(width,height);
    if (any(id>=uint2(width,height))) return;
    float2 uv = (float2(id)+.5)/float2(width,height);
    coarse.GetDimensions(width,height);
    float2 stepUV = .5/float2(width,height);
    float2 across = float2(stepUV.x,-stepUV.y);
    float3 sum = coarse.SampleLevel(linearClamp,uv+stepUV,0).rgb;
    sum += coarse.SampleLevel(linearClamp,uv-stepUV,0).rgb;
    sum += coarse.SampleLevel(linearClamp,uv+across,0).rgb;
    sum += coarse.SampleLevel(linearClamp,uv-across,0).rgb;
    combined[id] = float4(lerp(fine.Load(int3(id,0)).rgb,sum*.25,.72),1);
}
