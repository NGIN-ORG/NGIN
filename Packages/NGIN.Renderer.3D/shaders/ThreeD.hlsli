struct Varyings
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 relative : TEXCOORD1;
    nointerpolation float4 material : TEXCOORD2;
#ifdef NGIN_SURFACE
    nointerpolation float4 baseColor : TEXCOORD3;
    nointerpolation float4 emissionRoughness : TEXCOORD4;
    nointerpolation float4 factors : TEXCOORD5;
    nointerpolation uint4 maps : TEXCOORD6;
#endif
};

uint Threshold2x2(uint2 p)
{
    return 2 * ((p.x ^ p.y) & 1) + (p.y & 1);
}

// Ordered coverage leaves depth intact in discarded pixels. All triangles of
// an instance must use the same threshold at the same screen position.
float CoverageThreshold(float2 position)
{
    uint2 p = uint2(position);
    uint rank = 16 * Threshold2x2(p) + 4 * Threshold2x2(p >> 1) + Threshold2x2(p >> 2);
    return (rank + .5) / 64;
}
