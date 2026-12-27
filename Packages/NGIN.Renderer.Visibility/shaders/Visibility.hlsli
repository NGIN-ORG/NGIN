// Bounds must cover the deformed object. UV uses a top-left origin. Pass 1.0
// for nearestZ when the bound intersects the near plane or cannot be projected.
bool Occluded(StructuredBuffer<uint> a, StructuredBuffer<uint> b, float4 rect, float nearestZ)
{
    if (!(nearestZ > 0 && nearestZ < 1 && all(rect.xy >= 0) &&
          all(rect.zw <= 1) && all(rect.xy <= rect.zw))) return false;
    uint2 size = uint2(a[4], a[5]);
    // Include a full guard pixel at both ends, including exact tile boundaries.
    uint2 lo = (uint2)max(rect.xy * size - 1.0, 0.0);
    uint2 hi = min((uint2)(rect.zw * size + 1.0), size - 1);
    uint offset = 6, next = 6;
    bool useB = false;
    [loop]
    for (;;)
    {
        size = (size + 1) / 2;
        lo /= 2;
        hi /= 2;
        if (all(hi - lo <= 1)) break;
        const uint end = offset + size.x * size.y;
        offset = next;
        next = end;
        useB = !useB;
    }

    const uint top = offset + lo.y * size.x;
    const uint bottom = offset + hi.y * size.x;
    const uint4 samples = useB
        ? uint4(b[top + lo.x], b[top + hi.x], b[bottom + lo.x], b[bottom + hi.x])
        : uint4(a[top + lo.x], a[top + hi.x], a[bottom + lo.x], a[bottom + hi.x]);
    return all(asfloat(samples) > nearestZ + 0.00001);
}
