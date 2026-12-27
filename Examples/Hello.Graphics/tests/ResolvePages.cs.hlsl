#include "FilterPages.hlsli"

Texture2D<float4> tiles[32] : register(t0);
Texture2D<float4> coarseColor : register(t32);
Texture2D<float> coarseDepth : register(t33);
StructuredBuffer<uint> pages : register(t34);
RWStructuredBuffer<uint2> output : register(u35);

uint4 FilterTap(uint2 uv, uint slot, bool fine)
{
    if (fine)
    {
        const int3 local = int3(uv % 128, 0);
        return Tap(tiles[NonUniformResourceIndex(slot)].Load(local).rgb,
                   tiles[NonUniformResourceIndex(16 + slot)].Load(local).r);
    }
    const int3 local = int3(uv / 16, 0);
    return Tap(coarseColor.Load(local).rgb, coarseDepth.Load(local));
}

[numthreads(8, 8, 1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    const uint2 first = uint2(pages[256], pages[257]) + pixel * pages[258];
    uint slots[4];
    bool fine = true;
    [unroll] for (uint i = 0; i < 4; ++i)
    {
        const uint2 page = (first + Offset(i)) / 128;
        slots[i] = pages[page.y * 16 + page.x];
        fine = fine && slots[i] < 16;
    }
    // Explicit taps keep NonUniform on each SPIR-V image load with DXC.
    const uint4 sum = FilterTap(first, slots[0], fine) + FilterTap(first + Offset(1), slots[1], fine)
                    + FilterTap(first + Offset(2), slots[2], fine) + FilterTap(first + Offset(3), slots[3], fine);
    output[pixel.y * 256 + pixel.x] = uint2(Pack(sum), fine ? 1 : 0);
}
