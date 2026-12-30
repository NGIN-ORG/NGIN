// Four lattice corners in one vector. The coarser layer breaks up patches,
// the finer one adds flecks of grit, lichen or torn bark on static geometry.
float Grain(float2 uv)
{
    // Bit-cast the signed coordinates. A float-to-uint conversion would
    // collapse negative cells to zero on some SPIR-V targets.
    uint2 cell = asuint(int2(floor(uv)));
    uint4 corners = cell.x + uint4(0,1,0,1) + (cell.y + uint4(0,0,1,1)) * 21701u;
    corners = (corners ^ (corners >> 16)) * 0x7feb352du;
    corners = (corners ^ (corners >> 15)) * 0x846ca68bu;
    float4 values = (corners >> 16) / 65536.0;
    float2 t = frac(uv);
    t = t * t * (3 - 2 * t);
    float2 row = lerp(values.xz, values.yw, t.x);
    return lerp(row.x, row.y, t.y);
}

float3 Mist(float day, float3 direction, float3 sun)
{
    float haze = pow(saturate(dot(direction, sun)), 4);
    return lerp(float3(.21,.14,.29), float3(.255,.448,.537),day)
        + lerp(float3(.29,.067,.013), float3(.44,.264,.098),day) * haze;
}

float3 SkyColor(float3 direction, float3 sun, float day)
{
    float3 horizon = Mist(day, direction, sun);
    float3 zenith = lerp(float3(.035,.056,.19),float3(.061,.244,.59),day);
    return lerp(horizon, zenith, 1-exp(-max(direction.y,0)*2.6));
}
