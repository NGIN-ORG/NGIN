Texture2D<float> depth : register(t0);
RWStructuredBuffer<uint> dst : register(u1);

[numthreads(8, 8, 1)]
void main(uint2 p : SV_DispatchThreadID)
{
    uint2 size;
    depth.GetDimensions(size.x, size.y);
    const uint2 first = p * 2;
    if (any(first >= size)) return;
    const uint2 last = min(first + 1, size - 1);
    const uint2 extent = (size + 1) / 2;
    if (all(p == 0))
    {
        dst[0] = extent.x;
        dst[1] = extent.y;
        dst[2] = 6; // current level offset in this chain
        dst[3] = 6; // next free offset in the other chain
        dst[4] = size.x;
        dst[5] = size.y;
    }
    const float top = min(depth.Load(int3(first, 0)), depth.Load(int3(last.x, first.y, 0)));
    const float bottom = min(depth.Load(int3(first.x, last.y, 0)), depth.Load(int3(last, 0)));
    dst[6 + p.y * extent.x + p.x] = asuint(min(top, bottom));
}
