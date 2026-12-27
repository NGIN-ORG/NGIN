StructuredBuffer<uint> src : register(t0);
RWStructuredBuffer<uint> dst : register(u1);

[numthreads(8, 8, 1)]
void main(uint2 p : SV_DispatchThreadID)
{
    const uint2 size = uint2(src[0], src[1]);
    const uint2 first = p * 2;
    if (any(first >= size)) return;
    const uint2 last = min(first + 1, size - 1);
    const uint2 extent = (size + 1) / 2;
    const uint start = src[3];
    if (all(p == 0))
    {
        dst[0] = extent.x;
        dst[1] = extent.y;
        dst[2] = start;
        dst[3] = src[2] + size.x * size.y;
        dst[4] = src[4];
        dst[5] = src[5];
    }
    const uint top = src[2] + first.y * size.x;
    const uint bottom = src[2] + last.y * size.x;
    const float a = min(asfloat(src[top + first.x]), asfloat(src[top + last.x]));
    const float b = min(asfloat(src[bottom + first.x]), asfloat(src[bottom + last.x]));
    dst[start + p.y * extent.x + p.x] = asuint(min(a, b));
}
