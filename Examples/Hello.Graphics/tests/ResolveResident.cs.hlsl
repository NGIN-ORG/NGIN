#include "FilterPages.hlsli"

Texture2D<float4> albedo : register(t0);
Texture2D<float> depth : register(t1);
StructuredBuffer<uint> pages : register(t2);
RWStructuredBuffer<uint2> output : register(u3);

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    uint width, height;
    albedo.GetDimensions(width, height);
    const uint scale = 2048 / width;
    const uint2 first = uint2(pages[256], pages[257]) + pixel * pages[258];
    uint4 sum = 0;
    [unroll] for (uint i = 0; i < 4; ++i)
    {
        const int3 uv = int3((first + Offset(i)) / scale, 0);
        sum += Tap(albedo.Load(uv).rgb, depth.Load(uv));
    }
    output[pixel.y * 256 + pixel.x] = uint2(Pack(sum), scale == 1 ? 1 : 0);
}
