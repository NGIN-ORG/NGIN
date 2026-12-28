// Match Probe and ProbePage. The entire world shares an odd-metre XZ
// lattice. Neighboring columns can come from different terrain heights.
StructuredBuffer<float4> irradiance : register(t5);
static const float4 OpenSky = float4(0,0,0,1);

float4 ProbeColumn(int2 grid, float y, bool streamed)
{
    uint offset, stride, levels;
    float base;
    if (all(grid >= -16) && all(grid < 16))
    {
        uint2 local = uint2(grid + 16);
        offset = local.x + 32 * local.y;
        stride = 1024;
        levels = 9;
        base = -3;
    }
    else
    {
        if (!streamed) return OpenSky;
        int2 cell = int2(floor(float2(grid) * .125));
        uint2 local = uint2(grid - cell * 8);
        // Add a multiple of 13 to keep negative world cell indices positive.
        uint2 slot = uint2(cell + 65) % 13u;
        uint page = 9216 + 513 * (slot.x + 13 * slot.y);
        float4 tag = irradiance[page];
        if (tag.w == 0 || any(tag.xz != float2(cell))) return OpenSky;
        offset = page + 1 + local.x + 8 * local.y;
        stride = 64;
        levels = 8;
        base = tag.y;
    }
    float q = (y - base) * .5;
    float weight = saturate(min(q + 1, levels - q));
    q = clamp(q, 0, float(levels - 1));
    uint layer = min(uint(q), levels - 2);
    offset += stride * layer;
    float4 value = lerp(irradiance[offset], irradiance[offset + stride], q - layer);
    return lerp(OpenSky, value, weight);
}

float4 Indirect(float3 world, float active)
{
    if (active == 0) return OpenSky;
    // Use the rest pose so gusts cannot shift the lighting on a stable branch.
    float2 q = world.xz * .5 - .5;
    int2 cell = int2(floor(q));
    float2 f = frac(q);
    float y = world.y + .55;
    bool streamed = active > 1;
    float4 a = lerp(ProbeColumn(cell,y,streamed), ProbeColumn(cell + int2(1,0),y,streamed), f.x);
    float4 b = lerp(ProbeColumn(cell + int2(0,1),y,streamed), ProbeColumn(cell + 1,y,streamed), f.x);
    return lerp(a,b,f.y);
}
