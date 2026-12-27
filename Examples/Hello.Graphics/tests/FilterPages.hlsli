// All four taps use a consistent resolution. A missing neighbor forces the
// entire footprint to the pinned coarse maps, avoiding a seam along the edge.
uint Pack(uint4 sum)
{
    const uint4 c = (sum + 2) / 4;
    return c.x | (c.y << 8) | (c.z << 16) | (c.w << 24);
}

uint4 Tap(float3 albedo, float reversedDepth)
{
    return uint4(round(albedo * 255), reversedDepth > 0 ? 255 : 0);
}

uint2 Offset(uint tap)
{
    return uint2(tap & 1, tap >> 1);
}
